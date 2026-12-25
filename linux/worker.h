#pragma once
#include "engine.h"
#include <QMetaObject>
#include <QObject>
#include <QThread>
#include <utility>

namespace viewer {
struct Failure {
    QString message;
    bool canceled{}, password{};
};
using OnError = std::function<void(Failure)>;

// The Qt thread owns only plain snapshots. Library, document and all PDFium
// resources are created, used and torn down on the same worker thread.
class Worker : public QObject {
    Q_OBJECT
    QThread thread;
    QObject* endpoint = new QObject;
    std::unique_ptr<pdf::Library> library;
    std::unique_ptr<pdf::Document> document;
    using Flag = std::shared_ptr<std::atomic_bool>;
    Flag generation = std::make_shared<std::atomic_bool>(false);
    int pending{};

  public:
    using File = std::unique_ptr<pdf::Document>;
    Worker();
    ~Worker() override;
    bool busy() const { return pending != 0; }
    void cancel() { *generation = true; }
    // Forget outstanding read-only requests when a new draft or file is requested.
    void discard() {
        cancel();
        generation = std::make_shared<std::atomic_bool>(false);
        pending = 0;
    }

    template <class Work, class Ready> void run(Work work, Ready ready, OnError error) {
        if (pending >= pdf::maxJobs) {
            error({tr("Please wait for the current task to finish.")});
            return;
        }
        ++pending;
        auto token = generation;
        QMetaObject::invokeMethod(
            endpoint,
            [this, token, work, ready, error] {
                if (*token) {
                    // A discarded generation has no callbacks. An explicit cancel
                    // still needs a reply to release the progress UI.
                    deliver(token, [error] { error({{}, true}); });
                    return;
                }
                pdf::Cancel stop = [token] { return token->load(); };
                Failure failure;
                try {
                    if (!library)
                        library = std::make_unique<pdf::Library>();
                    using Result = decltype(work(document, stop));
                    auto value = std::make_shared<Result>(work(document, stop));
                    deliver(token, [value, ready] { ready(std::move(*value)); });
                    return;
                } catch (const pdf::PasswordNeeded&) {
                    failure.password = true;
                } catch (const pdf::Problem& problem) {
                    failure = {QString::fromStdWString(problem.message), problem.canceled};
                } catch (const std::bad_alloc&) {
                    failure.message = tr("There is not enough memory for this operation.");
                } catch (const std::exception& problem) {
                    failure.message = QString::fromUtf8(problem.what());
                } catch (...) {
                    failure.message = tr("The PDF could not be processed.");
                }
                deliver(token, [error, failure] { error(failure); });
            },
            Qt::QueuedConnection);
    }

  Q_SIGNALS:
    void idle();

  private:
    void deliver(const Flag& token, std::function<void()> done);
};
} // namespace viewer
