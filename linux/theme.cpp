#include "theme.h"
#include <QApplication>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QIconEngine>
#include <QPainter>
#include <QPainterPath>

namespace viewer {
namespace {
constexpr auto service = "org.freedesktop.portal.Desktop";
constexpr auto path = "/org/freedesktop/portal/desktop";
constexpr auto interface = "org.freedesktop.portal.Settings";
constexpr auto appearance = "org.freedesktop.appearance";
constexpr auto scheme = "color-scheme";

class Glyph : public QIconEngine {
    Icon symbol;

  public:
    explicit Glyph(Icon symbol) : symbol(symbol) {}
    QIconEngine* clone() const override { return new Glyph(symbol); }
    QPixmap pixmap(const QSize& size, QIcon::Mode mode, QIcon::State state) override {
        QPixmap pix(size);
        pix.fill(Qt::transparent);
        QPainter painter(&pix);
        paint(&painter, pix.rect(), mode, state);
        return pix;
    }
    void paint(QPainter* p, const QRect& rect, QIcon::Mode mode, QIcon::State state) override {
        p->save();
        p->setRenderHint(QPainter::Antialiasing);
        p->translate(rect.topLeft());
        p->scale(rect.width() / 24., rect.height() / 24.);
        auto palette = QApplication::palette();
        QColor ink = palette.color(mode == QIcon::Disabled ? QPalette::Disabled : QPalette::Active,
                                   QPalette::WindowText);
        if (mode != QIcon::Disabled && state == QIcon::On)
            ink = palette.link().color();
        p->setPen(QPen(ink, 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p->setBrush(Qt::NoBrush);
        auto line = [&](std::initializer_list<QPointF> pts) {
            p->drawPolyline(pts.begin(), int(pts.size()));
        };
        auto box = [&](int x, int y, int w, int h) { p->drawRoundedRect(QRectF(x, y, w, h), 1.6, 1.6); };
        switch (symbol) {
        case Icon::Open:
            line({{2, 18}, {2, 5}, {9, 5}, {11, 7}, {20, 7}, {20, 10}});
            line({{2, 19}, {6, 10}, {22, 10}, {18, 19}, {2, 19}});
            break;
        case Icon::Save:
            line({{3, 4}, {16, 4}, {21, 9}, {21, 21}, {3, 21}, {3, 4}});
            line({{7, 4}, {7, 10}, {16, 10}, {16, 4}});
            line({{7, 21}, {7, 15}, {17, 15}, {17, 21}});
            break;
        case Icon::Print:
            line({{6, 8}, {6, 3}, {18, 3}, {18, 8}});
            line({{6, 17}, {2, 17}, {2, 8}, {22, 8}, {22, 17}, {18, 17}});
            box(6, 13, 12, 8);
            p->drawPoint(18, 11);
            break;
        case Icon::Panel:
            box(2, 4, 20, 16);
            p->drawLine(9, 4, 9, 20);
            p->drawLine(5, 8, 6, 8);
            p->drawLine(5, 12, 6, 12);
            break;
        case Icon::Previous:
            line({{5, 15}, {12, 8}, {19, 15}});
            break;
        case Icon::Next:
            line({{5, 9}, {12, 16}, {19, 9}});
            break;
        case Icon::Plus:
            p->drawLine(12, 5, 12, 19);
            [[fallthrough]];
        case Icon::Minus:
            p->drawLine(5, 12, 19, 12);
            break;
        case Icon::FitPage:
            box(6, 2, 12, 20);
            line({{10, 8}, {12, 6}, {14, 8}});
            line({{10, 16}, {12, 18}, {14, 16}});
            p->drawLine(12, 6, 12, 18);
            break;
        case Icon::FitWidth:
            p->drawLine(2, 4, 2, 20);
            p->drawLine(22, 4, 22, 20);
            p->drawLine(5, 12, 19, 12);
            line({{8, 9}, {5, 12}, {8, 15}});
            line({{16, 9}, {19, 12}, {16, 15}});
            break;
        case Icon::Rotate:
            p->drawArc(QRectF(3, 3, 18, 18), 40 * 16, 305 * 16);
            line({{20, 2}, {20, 9}, {13, 9}});
            break;
        case Icon::Hand:
            line({{6, 13},  {6, 6},   {8, 5},  {9, 6},  {9, 11},  {9, 3},  {11, 2}, {12, 3},
                  {12, 10}, {12, 4},  {14, 3}, {15, 4}, {15, 11}, {15, 6}, {17, 5}, {18, 6},
                  {18, 15}, {16, 21}, {9, 21}, {2, 13}, {3, 11},  {6, 13}});
            break;
        case Icon::Search:
            p->drawEllipse(QRectF(3, 3, 13, 13));
            p->drawLine(14, 14, 21, 21);
            break;
        case Icon::Edit:
        case Icon::Pen:
        case Icon::Change:
            line({{4, 20}, {5, 15}, {17, 3}, {21, 7}, {9, 19}, {4, 20}});
            p->drawLine(14, 6, 18, 10);
            if (symbol == Icon::Edit)
                p->drawLine(13, 20, 21, 20);
            break;
        case Icon::Pick:
            line({{5, 3}, {20, 13}, {13, 14}, {10, 21}, {5, 3}});
            break;
        case Icon::Add:
            line({{3, 7}, {3, 4}, {17, 4}, {17, 7}});
            p->drawLine(10, 4, 10, 20);
            p->drawLine(6, 20, 13, 20);
            p->drawLine(16, 15, 22, 15);
            p->drawLine(19, 12, 19, 18);
            break;
        case Icon::Highlight:
            line({{6, 14}, {16, 3}, {21, 8}, {11, 19}, {6, 14}});
            line({{7, 15}, {4, 19}, {8, 19}, {10, 18}});
            p->drawLine(3, 22, 20, 22);
            break;
        case Icon::Delete:
            line({{5, 7}, {7, 21}, {17, 21}, {19, 7}});
            p->drawLine(3, 6, 21, 6);
            line({{9, 6}, {9, 3}, {15, 3}, {15, 6}});
            p->drawLine(10, 10, 10, 17);
            p->drawLine(14, 10, 14, 17);
            break;
        case Icon::Redo:
            p->translate(24, 0);
            p->scale(-1, 1);
            [[fallthrough]];
        case Icon::Undo: {
            QPainterPath curve(QPointF(4, 9));
            curve.cubicTo(12, 9, 20, 7, 20, 19);
            p->drawPath(curve);
            line({{9, 4}, {4, 9}, {9, 14}});
            break;
        }
        case Icon::Close:
            p->drawLine(6, 6, 18, 18);
            p->drawLine(6, 18, 18, 6);
            break;
        case Icon::Color:
            p->drawEllipse(QRectF(4, 4, 16, 16));
            p->setBrush(ink);
            p->drawChord(QRectF(4, 4, 16, 16), 45 * 16, 180 * 16);
            break;
        case Icon::More:
            p->setBrush(ink);
            for (int x : {5, 12, 19})
                p->drawEllipse(QPointF(x, 12), .8, .8);
            break;
        }
        p->restore();
    }
};
} // namespace
QIcon icon(Icon glyph) {
    return QIcon(new Glyph(glyph));
}

Theme::Theme(Mode mode) : active(mode) {
    systemDark = qApp->palette().window().color().lightness() < 128;
    qApp->installEventFilter(this);
    apply();
    auto bus = QDBusConnection::sessionBus();
    if (!bus.isConnected())
        return;
    bus.connect(service, path, interface, "SettingChanged", this,
                SLOT(changed(QString, QString, QDBusVariant)));
    auto message = QDBusMessage::createMethodCall(service, path, interface, "Read");
    message << QString(appearance) << QString(scheme);
    auto read = new QDBusPendingCallWatcher(bus.asyncCall(message, 2500), this);
    connect(read, &QDBusPendingCallWatcher::finished, this, [this, read] {
        auto result = read->reply();
        read->deleteLater();
        if (result.type() == QDBusMessage::ReplyMessage && !result.arguments().isEmpty())
            changed(appearance, scheme, QDBusVariant(result.arguments().front()));
    });
}
void Theme::changed(QString group, QString key, QDBusVariant value) {
    if (group != appearance || key != scheme)
        return;
    auto v = value.variant();
    while (v.metaType() == QMetaType::fromType<QDBusVariant>())
        v = v.value<QDBusVariant>().variant();
    portal = v.toInt();
    if (active == System)
        apply();
}
bool Theme::eventFilter(QObject* target, QEvent* event) {
    if (!applying && target == qApp && event->type() == QEvent::ApplicationPaletteChange &&
        qApp->palette() != applied) {
        systemDark = qApp->palette().window().color().lightness() < 128;
        apply();
    }
    return false;
}
void Theme::set(Mode mode) {
    active = mode;
    apply();
}
void Theme::apply() {
    bool dark = active == Dark || (active == System && (portal == 1 || (portal != 2 && systemDark)));
    applying = true;
    QPalette palette;
    auto set = [&](QPalette::ColorRole role, const char* light, const char* night) {
        palette.setColor(role, QColor(dark ? night : light));
    };
    set(QPalette::Window, "#f9fafb", "#24282d");
    set(QPalette::WindowText, "#223041", "#ecf0f4");
    set(QPalette::Button, "#f6f8fa", "#30363e");
    set(QPalette::ButtonText, "#223041", "#ecf0f4");
    set(QPalette::Base, "#ffffff", "#1d2126");
    set(QPalette::AlternateBase, "#f0f3f6", "#2c3238");
    set(QPalette::Text, "#1c2b36", "#f3f5f8");
    set(QPalette::PlaceholderText, "#647485", "#a9b4c0");
    set(QPalette::ToolTipBase, "#ffffff", "#373e47");
    set(QPalette::ToolTipText, "#1c2b36", "#f0f4f8");
    set(QPalette::Light, "#ffffff", "#505962");
    set(QPalette::Midlight, "#e1e6eb", "#444b52");
    set(QPalette::Mid, "#d4dce3", "#3e464f");
    set(QPalette::Dark, "#acb9c3", "#171b20");
    set(QPalette::Shadow, "#7d8993", "#101418");
    set(QPalette::Highlight, "#00776f", "#08786e");
    set(QPalette::HighlightedText, "#ffffff", "#ffffff");
    set(QPalette::Link, "#006e67", "#69d7c7");
    set(QPalette::LinkVisited, "#166569", "#8bdece");
    for (auto role : {QPalette::WindowText, QPalette::ButtonText, QPalette::Text})
        palette.setColor(QPalette::Disabled, role, QColor(dark ? "#79838e" : "#98a3ae"));
    applied = palette;
    qApp->setPalette(palette);
    qApp->setStyleSheet(
        QStringLiteral(
            "QMenuBar { padding: 2px 4px; }"
            "QMenuBar::item { padding: 4px 8px; }"
            "QMenuBar::item:selected { background: %1; border-radius: 4px; }"
            "QToolBar { border: none; border-bottom: 1px solid %2; spacing: 3px; padding: 5px 8px; }"
            "QToolBar::separator { background: %2; width: 1px; margin: 6px 5px; }"
            "QToolBar QToolButton { border: none; padding: 7px; border-radius: 5px; }"
            "QToolBar QToolButton#qt_toolbar_ext_button { padding: 1px; }"
            "QToolBar QToolButton:hover:enabled { background: %1; }"
            "QToolBar QToolButton:checked { color: %3; background: %4; }"
            "QToolBar QLineEdit, QToolBar QDoubleSpinBox { border: 1px solid %2; border-radius: 5px; "
            "padding: 5px; }"
            "QToolBar QLineEdit:focus { border: 1px solid %3; }"
            "QToolBar QLabel {padding: 0px 4px;}"
            "QStatusBar { border-top: 1px solid %2; padding: 2px 8px; }"
            "QStatusBar::item { border: none; }"
            "QSplitter::handle { background: %2; }"
            "QPushButton#openButton { background: #00776f; color: white; border: 0; border-radius: 7px; "
            "padding: 10px 28px; font-weight: bold; }"
            "QPushButton#openButton:hover { background: #00665e; }"
            "QPushButton#openButton:focus { border: 2px solid %3; }"
            "QToolTip { border: 1px solid %2; padding: 4px; }")
            .arg(dark ? "#363e47" : "#e8edf1", palette.mid().color().name(), palette.link().color().name(),
                 dark ? "#1d4c4a" : "#d8f1ec"));
    applying = false;
}
} // namespace viewer
