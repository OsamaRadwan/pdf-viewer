#include "sidebar.h"
#include <QAbstractListModel>
#include <QPainter>
#include <QScrollBar>
#include <QStyledItemDelegate>

namespace viewer {
class PageList final : public QAbstractListModel {
    int length{};

  public:
    using QAbstractListModel::QAbstractListModel;
    void reset(int n) {
        beginResetModel();
        length = n;
        endResetModel();
    }
    int rowCount(const QModelIndex& parent) const override { return parent.isValid() ? 0 : length; }
    QVariant data(const QModelIndex& i, int role) const override {
        if (role == Qt::DisplayRole || role == Qt::AccessibleTextRole)
            return tr("Page %1").arg(i.row() + 1);
        return {};
    }
};
class PageDelegate final : public QStyledItemDelegate {
    Sidebar& sidebar;

  public:
    explicit PageDelegate(Sidebar& sidebar) : QStyledItemDelegate(&sidebar), sidebar(sidebar) {}
    QSize sizeHint(const QStyleOptionViewItem&, const QModelIndex&) const override { return {148, 178}; }
    void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& i) const override {
        painter->save();
        auto r = option.rect.adjusted(6, 4, -6, -4);
        auto label = option.palette.windowText().color();
        if (option.state & QStyle::State_Selected) {
            QColor accent = option.palette.link().color();
            label = accent;
            accent.setAlpha(32);
            painter->setPen(Qt::NoPen);
            painter->setBrush(accent);
            painter->drawRoundedRect(r, 6, 6);
        }
        sidebar.thumbnail(*painter, r.adjusted(6, 9, -6, -28), i.row());
        painter->setPen(label);
        painter->drawText(r.adjusted(0, r.height() - 26, 0, -3), Qt::AlignCenter,
                          QString::number(i.row() + 1));
        painter->restore();
    }
};
Sidebar::Sidebar(Worker& worker, Canvas& canvas, QWidget* parent)
    : QTabWidget(parent), worker(worker), canvas(canvas) {
    setObjectName("sidebar");
    setDocumentMode(true);
    setMinimumWidth(170);
    setMaximumWidth(450);
    pages = new QListView(this);
    pages->setObjectName("pages");
    pages->setAccessibleName(tr("Page thumbnails"));
    pages->setModel(model = new PageList(this));
    pages->setItemDelegate(new PageDelegate(*this));
    pages->setUniformItemSizes(true);
    pages->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    pages->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    pages->setFrameShape(QFrame::NoFrame);
    addTab(pages, tr("Pages"));
    outline = new QTreeWidget(this);
    outline->setObjectName("outline");
    outline->setAccessibleName(tr("Bookmarks"));
    outline->setHeaderHidden(true);
    outline->setFrameShape(QFrame::NoFrame);
    outline->setIndentation(15);
    outline->setUniformRowHeights(true);
    addTab(outline, tr("Bookmarks"));
    connect(this, &QTabWidget::currentChanged, this, &Sidebar::demand);
    connect(pages->verticalScrollBar(), &QScrollBar::valueChanged, this, &Sidebar::demand);
    connect(pages->verticalScrollBar(), &QScrollBar::rangeChanged, this, &Sidebar::demand);
    auto navigate = [this](QModelIndex index) {
        if (index.isValid() && index.row() != this->canvas.pages.page)
            this->canvas.jump(index.row());
    };
    connect(pages, &QListView::clicked, this, navigate);
    connect(pages, &QListView::activated, this, navigate);
    connect(outline, &QTreeWidget::itemExpanded, this, [this](QTreeWidgetItem* item) {
        if (!item->childCount() && std::find(branches.begin(), branches.end(), item) == branches.end()) {
            branches.push_back(item);
            Q_EMIT demand();
        }
    });
    auto visit = [this](QTreeWidgetItem* item) {
        auto it = targets.find(item->data(0, Qt::UserRole).toInt());
        if (it != targets.end() && it->second.enabled())
            Q_EMIT follow(it->second);
    };
    connect(outline, &QTreeWidget::itemClicked, this, visit);
    connect(outline, &QTreeWidget::itemActivated, this, visit);
}
void Sidebar::reset() {
    thumbs.clear();
    failed.clear();
    targets.clear();
    branches.clear();
    outline->clear();
    branches.push_back(outline->invisibleRootItem());
    model->reset(canvas.pages.count());
    sync();
}
void Sidebar::sync() {
    int i = canvas.pages.page;
    if (canvas.pages.count() && pages->currentIndex().row() != i) {
        auto index = model->index(i, 0);
        pages->setCurrentIndex(index);
        pages->scrollTo(index);
    }
    pages->viewport()->update();
}
Tile Sidebar::tile(int i) const {
    auto scale = std::min(2., pages->devicePixelRatioF());
    return previewTile(canvas.id, i, canvas.pages.geometry(i).points, canvas.pages.opts.rotation,
                       qRound(126 * scale), qRound(133 * scale), Purpose::Thumbnail);
}
void Sidebar::thumbnail(QPainter& painter, QRect rect, int index) {
    if (index >= canvas.pages.count())
        return;
    auto t = tile(index);
    auto size = QSize(t.width, t.height).scaled(rect.size().boundedTo({126, 133}), Qt::KeepAspectRatio);
    QRect target({}, size);
    target.moveCenter(rect.center());
    painter.fillRect(target.adjusted(-1, -1, 1, 1), palette().mid());
    painter.fillRect(target, Qt::white);
    if (auto r = thumbs.get(t)) {
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        painter.drawImage(target, imageOf(*r));
    }
}
bool Sidebar::readBranch() {
    if (branches.empty())
        return false;
    auto node = branches.front();
    int parent = node->data(0, Qt::UserRole).toInt();
    worker.run([parent](Worker::File& doc, const Cancel&) { return doc->children(parent); },
               [this, node, parent](std::vector<Bookmark> entries) {
                   branches.pop_front();
                   if (entries.empty() && !parent) {
                       auto item = new QTreeWidgetItem(node, {tr("No bookmarks")});
                       item->setDisabled(true);
                   }
                   node->setChildIndicatorPolicy(QTreeWidgetItem::DontShowIndicatorWhenChildless);
                   for (auto& entry : entries) {
                       auto item = new QTreeWidgetItem(node, {QString::fromStdWString(entry.title)});
                       item->setData(0, Qt::UserRole, entry.id);
                       if (entry.children)
                           item->setChildIndicatorPolicy(QTreeWidgetItem::ShowIndicator);
                       if (!entry.children && !entry.target.enabled())
                           item->setDisabled(true);
                       targets[entry.id] = std::move(entry.target);
                   }
               },
               [this](Failure f) {
                   branches.pop_front();
                   Q_EMIT message(f.message);
               });
    return true;
}
bool Sidebar::request() {
    if (!isVisible() || !canvas.pages.count())
        return false;
    if (currentIndex() == 1)
        return readBranch();
    auto first = pages->indexAt({5, 1});
    if (!first.isValid())
        return false;
    int end = std::min(canvas.pages.count(), first.row() + 2 + pages->viewport()->height() / 178);
    for (int i = first.row(); i < end; ++i) {
        if (canvas.measure(i))
            return true;
        auto t = tile(i);
        if (canvas.pages.geometry(i).failed || thumbs.get(t) ||
            std::find(failed.begin(), failed.end(), t) != failed.end())
            continue;
        worker.run([t](Worker::File& doc, const Cancel& stop) { return doc->render(t, stop); },
                   [this](std::unique_ptr<Raster> result) {
                       thumbs.put(std::move(result));
                       pages->viewport()->update();
                   },
                   [this, t](Failure f) {
                       failed.push_back(t);
                       Q_EMIT message(f.message);
                   });
        return true;
    }
    return false;
}
} // namespace viewer
