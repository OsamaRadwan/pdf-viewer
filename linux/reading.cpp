#include "window.h"
#include <QDialogButtonBox>
#include <QFileInfo>
#include <QFormLayout>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QVBoxLayout>

namespace viewer {
void Window::showFind() {
    findbar->show();
    cmd("find")->setChecked(true);
    query->setFocus();
    query->selectAll();
}
void Window::resetSearch() {
    ++search.serial;
    search.active = false;
    canvas->match.reset();
    findLabel->clear();
    canvas->viewport()->update();
    updateSelection();
}
void Window::find(bool backwards) {
    if (!ready())
        return;
    if (query->text().isEmpty()) {
        showFind();
        return;
    }
    findbar->show();
    cmd("find")->setChecked(true);
    canvas->clearSelection();
    auto& previous = canvas->match;
    search.start = previous ? previous->page : canvas->pages.page;
    int offset = previous ? (backwards ? previous->first : previous->after) : -1;
    search.boundary = offset;
    search.request = {query->text().toStdWString(), backwards, matchCase->isChecked(), search.start, offset};
    ++search.serial;
    search.active = true;
    search.skipped = false;
    search.visited = 0;
    findLabel->setText(tr("Searching…"));
    schedule();
}
void Window::searchNext() {
    auto step = [this, serial = search.serial](std::unique_ptr<Match> found, bool skipped) {
        if (!search.active || serial != search.serial)
            return;
        search.skipped |= skipped;
        if (found) {
            search.active = false;
            Point uv{.5, .5};
            if (!found->boxes.empty()) {
                auto b = found->boxes.front();
                uv = {(b.left + b.right) * .5, (b.top + b.bottom) * .5};
            }
            int page = found->page;
            canvas->match = std::move(found);
            canvas->goTo({page, uv}, canvas->center(), page != canvas->pages.page);
            findLabel->setText(tr("Page %1").arg(page + 1));
            return;
        }
        ++search.visited;
        if (search.visited >= info.pages + (search.boundary >= 0)) {
            search.active = false;
            canvas->match.reset();
            canvas->viewport()->update();
            updateSelection();
            findLabel->setText(search.skipped ? tr("Pages skipped") : tr("No matches"));
            return;
        }
        auto& request = search.request;
        request.page = (request.page + (request.backwards ? -1 : 1) + info.pages) % info.pages;
        request.offset = -1;
        request.boundary = request.page == search.start ? search.boundary : -1;
        if (!(search.visited % 10))
            findLabel->setText(tr("Searching %1 / %2").arg(search.visited).arg(info.pages));
    };
    worker.run([request = search.request](Worker::File& doc,
                                          const Cancel& stop) { return doc->find(request, stop); },
               [step](std::unique_ptr<Match> match) { step(std::move(match), false); },
               [step](Failure) { step({}, true); });
}
void Window::information() {
    int index = canvas->pages.page;
    worker.run(
        [index](Worker::File& doc, const Cancel&) { return std::pair(doc->properties(), doc->size(index)); },
        [this, index](std::pair<Properties, Size> result) {
            QDialog dialog(this);
            dialog.setWindowTitle(tr("File information"));
            auto* form = new QFormLayout(&dialog);
            form->setContentsMargins(22, 20, 22, 16);
            form->setVerticalSpacing(12);
            auto field = [&](QString title, QString value) {
                auto* label = new QLabel;
                label->setTextFormat(Qt::PlainText);
                label->setWordWrap(true);
                label->setText(value.isEmpty() ? QStringLiteral("—") : value);
                label->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
                label->setMaximumWidth(420);
                form->addRow(title, label);
            };
            field(tr("File"), path());
            field(tr("Title"), QString::fromStdWString(result.first.title).left(400));
            field(tr("Author"), QString::fromStdWString(result.first.author).left(200));
            field(tr("Size"), locale().formattedDataSize(qint64(info.source->size())));
            field(tr("Pages"), QString::number(info.pages));
            field(tr("Page %1").arg(index + 1), tr("%1 × %2 pt").arg(result.second.w).arg(result.second.h));
            field(tr("Copy text"), info.canCopy ? tr("Allowed") : tr("Restricted"));
            field(tr("Print"), !info.canPrint       ? tr("Restricted")
                               : info.lowResolution ? tr("Up to 150 dpi")
                                                    : tr("Allowed"));
            field(tr("Edit"), info.canEdit ? tr("Allowed") : tr("Read only"));
            auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close);
            connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
            form->addRow(buttons);
            dialog.exec();
        },
        [this](Failure f) { warn(f.message); });
}
void Window::pageText() {
    if (!info.canCopy)
        return;
    int index = canvas->pages.page;
    worker.run([index](Worker::File& doc, const Cancel& stop) { return doc->text(index, false, stop); },
               [this](std::unique_ptr<PageText> result) {
                   if (result->value.empty()) {
                       say(tr("This page has no selectable text."));
                       return;
                   }
                   QDialog dialog(this);
                   dialog.setWindowTitle(tr("Text on page %1").arg(result->page + 1));
                   dialog.resize(640, 510);
                   auto* box = new QVBoxLayout(&dialog);
                   auto* text = new QPlainTextEdit;
                   text->setReadOnly(true);
                   text->setAccessibleName(tr("Page text"));
                   text->setPlainText(QString::fromStdWString(result->value));
                   box->addWidget(text);
                   auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close);
                   connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
                   box->addWidget(buttons);
                   dialog.exec();
               },
               [this](Failure f) { warn(f.message); });
}
void Window::help() {
    QMessageBox box(this);
    box.setWindowTitle(tr("PDF Viewer shortcuts"));
    box.setTextFormat(Qt::PlainText);
    box.setText(tr("Ctrl+O   Open a PDF       Ctrl+N   New window\n"
                   "Ctrl+S   Save a copy        Ctrl+P    Print\n"
                   "Ctrl+F   Find text             F3 / Shift+F3   Next / Previous\n"
                   "Ctrl+G   Go to page        F4   Pages and bookmarks\n"
                   "Ctrl+0   Fit page    Ctrl+1   100%    Ctrl+2   Fit width\n"
                   "Ctrl+wheel   Zoom at pointer    H   Hand tool\n"
                   "Ctrl+R   Rotate view        F11   Full screen\n\n"
                   "Ctrl+E   Edit PDF             Ctrl+Z / Ctrl+Y   Undo / Redo\n"
                   "Double-click text to change it. Drag objects to move them.\n"
                   "F6 / Shift+F6   Cycle through objects    Delete   Remove\n"
                   "Arrow keys   Nudge an object    Shift+arrow   Move farther\n\n"
                   "Save to a separate file. Edits are unsuitable for secure redaction.\n"
                   "Scans need an existing text layer for search and selection."));
    box.exec();
}
} // namespace viewer
