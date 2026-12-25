#include "window.h"
#include <QColorDialog>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QMessageBox>
#include <QVBoxLayout>

namespace viewer {
void Window::setEditing(bool enabled) {
    if (enabled && (!ready() || !info.canEdit))
        return;
    editing = enabled;
    tools->setVisible(enabled);
    mode(enabled ? Tool::Pick : Tool::Select);
}
void Window::mode(Tool tool) {
    canvas->setTool(tool);
    cmd("pick")->setChecked(tool == Tool::Pick);
    cmd("add")->setChecked(tool == Tool::Add);
    cmd("highlight")->setChecked(tool == Tool::Highlight);
    cmd("pen")->setChecked(tool == Tool::Pen);
    arrangeTools();
    if (tool == Tool::Pen || tool == Tool::Highlight) {
        QPixmap swatch(16, 16);
        swatch.fill(tool == Tool::Pen ? canvas->pen : canvas->marker);
        cmd("color")->setIcon(QIcon(swatch));
    } else
        cmd("color")->setIcon(icon(Icon::Color));
    canvas->setFocus();
    updateControls();
}
void Window::chooseColor() {
    auto& color = canvas->tool == Tool::Highlight ? canvas->marker : canvas->pen;
    auto chosen = QColorDialog::getColor(color, this, tr("Choose a color"));
    if (chosen.isValid()) {
        color = chosen;
        mode(canvas->tool);
    }
}
void Window::type(int page, Point where, Element target) {
    if (!ready() || !info.canEdit || page < 0 || page >= info.pages || target.image)
        return;
    Edit edit{EditKind::Text, page, target};
    edit.from = where;
    edit.viewRotation = canvas->pages.opts.rotation;
    if (!target.valid()) {
        textDialog(edit);
        return;
    }
    begin(tr("Reading text…"));
    worker.run([page, target](Worker::File& doc, const Cancel&) { return doc->describe(page, target); },
               [this, edit](TextSpec spec) {
                   finish();
                   auto prepared = edit;
                   prepared.label = std::move(spec);
                   textDialog(std::move(prepared));
               },
               [this](Failure f) { failed(f); });
}
void Window::textDialog(Edit edit) {
    QDialog dialog(this);
    dialog.setObjectName("textDialog");
    dialog.setWindowTitle(edit.target.valid() ? tr("Change text") : tr("Add text"));
    auto* layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(20, 18, 20, 16);
    layout->setSpacing(14);
    auto* fields = new QFormLayout;
    fields->setVerticalSpacing(12);
    auto* text = new QLineEdit(QString::fromStdWString(edit.label.text));
    text->setObjectName("newText");
    text->setMaxLength(int(maxEditText));
    text->setMinimumWidth(310);
    fields->addRow(tr("&Text"), text);
    auto* face = new QComboBox;
    face->setObjectName("font");
    if (edit.target.valid()) {
        auto font = QString::fromStdWString(edit.label.originalFont);
        face->addItem(font.isEmpty() ? tr("Original font") : tr("Original (%1)").arg(font),
                      int(Typeface::Original));
    }
    face->addItem(tr("Sans serif"), int(Typeface::Sans));
    face->addItem(tr("Sans serif bold"), int(Typeface::Bold));
    face->addItem(tr("Serif"), int(Typeface::Serif));
    face->addItem(tr("Monospace"), int(Typeface::Mono));
    face->setCurrentIndex(std::max(0, face->findData(int(edit.label.face))));
    fields->addRow(tr("&Font"), face);
    auto* size = new QDoubleSpinBox;
    size->setObjectName("fontSize");
    size->setRange(1, 1000);
    size->setDecimals(2);
    size->setValue(edit.label.points);
    size->setSuffix(tr(" pt"));
    fields->addRow(tr("&Size"), size);
    auto* color = new QPushButton;
    color->setAutoDefault(false);
    color->setObjectName("fontColor");
    auto selected = colorOf(edit.label.color);
    auto update = [&] {
        QPixmap swatch(18, 18);
        swatch.fill(selected);
        color->setIcon(QIcon(swatch));
        color->setText(selected.name().toUpper());
    };
    update();
    connect(color, &QPushButton::clicked, &dialog, [&] {
        auto chosen = QColorDialog::getColor(selected, &dialog, tr("Text color"));
        if (chosen.isValid()) {
            selected = chosen;
            update();
        }
    });
    fields->addRow(tr("&Color"), color);
    layout->addLayout(fields);
    auto* note =
        new QLabel(edit.target.valid() ? tr("If the original font lacks a character, choose another font.")
                                       : tr("Text starts at the point you selected and stays on one line."));
    note->setWordWrap(true);
    layout->addWidget(note);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    auto* apply = buttons->button(QDialogButtonBox::Ok);
    apply->setText(edit.target.valid() ? tr("Apply") : tr("Add text"));
    apply->setEnabled(!text->text().trimmed().isEmpty());
    connect(text, &QLineEdit::textChanged, &dialog,
            [apply](QString s) { apply->setEnabled(!s.trimmed().isEmpty()); });
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);
    apply->setDefault(true);
    text->selectAll();
    text->setFocus();
    if (dialog.exec() != QDialog::Accepted)
        return;
    edit.label.text = text->text().toStdWString();
    edit.label.face = Typeface(face->currentData().toInt());
    edit.label.points = float(size->value());
    edit.label.color = colorOf(selected);
    change(std::move(edit));
}
void Window::removeObject() {
    if (!ready() || !canvas->selected.valid())
        return;
    change({EditKind::Remove, canvas->selectedPage, canvas->selected});
}
void Window::deletePage() {
    if (!ready() || !info.canEdit || info.pages < 2)
        return;
    int page = canvas->pages.page;
    if (QMessageBox::question(
            this, tr("Delete page"), tr("Delete page %1 from the edited copy?").arg(page + 1),
            QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) == QMessageBox::Yes)
        change({EditKind::DeletePage, page});
}
} // namespace viewer
