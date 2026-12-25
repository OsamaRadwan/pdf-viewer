#include "worker.h"

namespace viewer {
Worker::Worker() {
    endpoint->moveToThread(&thread);
    connect(&thread, &QThread::finished, endpoint, &QObject::deleteLater);
    thread.setObjectName("PDFium");
    thread.start();
}
Worker::~Worker() {
    discard();
    QMetaObject::invokeMethod(
        endpoint,
        [this] {
            document.reset();
            library.reset();
        },
        Qt::BlockingQueuedConnection);
    thread.quit();
    thread.wait();
}
void Worker::deliver(const Flag& token, std::function<void()> done) {
    QMetaObject::invokeMethod(
        this,
        [this, token, done] {
            if (token != generation)
                return;
            --pending;
            if (*token && !pending)
                generation = std::make_shared<std::atomic_bool>(false);
            done();
            if (!pending)
                Q_EMIT idle();
        },
        Qt::QueuedConnection);
}
} // namespace viewer
