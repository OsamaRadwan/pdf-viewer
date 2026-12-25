#pragma once
#include <QDBusVariant>
#include <QIcon>
#include <QObject>
#include <QPalette>

namespace viewer {
enum class Icon {
    Open,
    Save,
    Print,
    Panel,
    Previous,
    Next,
    Minus,
    Plus,
    FitPage,
    FitWidth,
    Rotate,
    Hand,
    Search,
    Edit,
    Pick,
    Add,
    Highlight,
    Pen,
    Delete,
    Undo,
    Redo,
    Close,
    Color,
    Change,
    More
};
QIcon icon(Icon symbol);

class Theme : public QObject {
    Q_OBJECT
  public:
    enum Mode { System, Light, Dark };
    explicit Theme(Mode mode);
    void set(Mode mode);
    Mode mode() const { return active; }

  private Q_SLOTS:
    void changed(QString group, QString key, QDBusVariant value);

  private:
    Mode active;
    int portal{};
    bool systemDark{}, applying{};
    QPalette applied;
    bool eventFilter(QObject* target, QEvent* event) override;
    void apply();
};
} // namespace viewer
