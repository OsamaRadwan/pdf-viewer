#include "engine.h"
#include <filesystem>
#include <fstream>
#include <cstdio>
#include <stdexcept>

using namespace pdf;
namespace fs = std::filesystem;
namespace {
#define EXPECT(...)                                                                                          \
    do {                                                                                                     \
        if (!(__VA_ARGS__))                                                                                  \
            throw std::runtime_error(#__VA_ARGS__ " at editor_tests.cpp:" + std::to_string(__LINE__));       \
    } while (false)
std::wstring sample(const wchar_t* name) {
    return fullPath(std::wstring(L".build\\fixtures\\") + name);
}
std::string data(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    EXPECT(file.good());
    return {std::istreambuf_iterator<char>(file), {}};
}
void reject(const std::function<void()>& action) {
    try {
        action();
    } catch (const Problem&) {
        return;
    }
    throw std::runtime_error("Unsafe edit accepted");
}
Element locate(Document& doc, int page, const std::wstring& needle) {
    for (auto& e : doc.elements(page)) {
        if (e.image)
            continue;
        auto label = doc.describe(page, e);
        if (label.text.find(needle) != label.text.npos)
            return e;
    }
    throw std::runtime_error("Expected text object missing");
}
std::shared_ptr<const Edit> op(Edit edit) {
    return std::make_shared<const Edit>(std::move(edit));
}
bool contains(Document& doc, int page, const std::wstring& text) {
    return doc.text(page, false)->value.find(text) != std::wstring::npos;
}
void textAndInk() {
    auto path = sample(L"o01.pdf");
    auto bytes = data(path);
    Document source(path);
    EXPECT(source.info().canEdit);
    auto title = locate(source, 0, L"A walk among trees");
    auto spec = source.describe(0, title);
    EXPECT(spec.points == 36 && spec.face == Typeface::Original);
    spec.text = L"An edited field guide";
    Edit change{EditKind::Text, 0, title};
    change.label = spec;
    Revision history{op(change)};
    auto modified = source.revised(history);
    EXPECT(contains(*modified, 0, spec.text) && !contains(*modified, 0, L"A walk among trees"));
    EXPECT(contains(source, 0, L"A walk among trees"));
    puts("PASS existing text replaced while source is unchanged");
    auto updated = locate(*modified, 0, spec.text);
    auto current = modified->describe(0, updated);
    EXPECT(current.originalFont == spec.originalFont && current.color == spec.color);
    Edit add{EditKind::Text, 0};
    add.from = {.1, .821};
    add.label = {L"New searchable text", 17, RGB(15, 86, 190), Typeface::Bold};
    history.push_back(op(add));
    auto both = modified->revised(history);
    EXPECT(contains(*both, 0, add.label.text));
    auto added = locate(*both, 0, add.label.text);
    auto addedText = both->describe(0, added);
    EXPECT(addedText.points == 17 && addedText.color == add.label.color);
    Edit move{EditKind::Move, 0, added, {.1, .821}, {.16, .84}};
    history.push_back(op(move));
    Edit highlight{EditKind::Highlight, 0, {}, {.082, .512}, {.44, .542}};
    highlight.color = RGB(255, 224, 40);
    history.push_back(op(highlight));
    Edit ink{EditKind::Ink, 0};
    ink.stroke = {{.6, .82}, {.64, .85}, {.7, .78}, {.72, .8}};
    ink.thickness = 3;
    history.push_back(op(ink));
    auto final = source.revised(history);
    auto newBox = locate(*final, 0, add.label.text).bounds;
    EXPECT(std::abs(newBox.left - added.bounds.left - .06) < .002);
    EXPECT(std::abs(newBox.top - added.bounds.top - .019) < .002);
    auto output = fullPath(L".build\\edit-guide.pdf");
    final->saveEdited(output, true);
    Document reopened(output);
    EXPECT(contains(reopened, 0, spec.text) && contains(reopened, 0, add.label.text));
    EXPECT(!contains(reopened, 0, L"A walk among trees"));
    EXPECT(contains(reopened, 0, L"Look for small differences"));
    auto removed = reopened.revised({op({EditKind::Remove, 0, locate(reopened, 0, spec.text)})});
    EXPECT(!contains(*removed, 0, spec.text) && contains(*removed, 0, add.label.text));
    auto undone = final->revised({});
    EXPECT(contains(*undone, 0, L"A walk among trees") && !contains(*undone, 0, add.label.text));
    EXPECT(data(path) == bytes);
    reject([&] { final->saveEdited(path, true); });
    reject([&] { final->saveEdited(output, false); });
    reject([&] { source.revised({op({EditKind::DeletePage, 0})}); });
    reject([&] { source.revised(history, [] { return true; }); });
    reject([&] { source.revised({op(move)}); });
    puts("PASS add, move, highlight, draw, reopen, remove text, undo, stale selection and last-page "
         "protection");
}
void pageChanges() {
    Document scan(sample(L"m02-mixed-scan.pdf"));
    auto images = scan.elements(0);
    EXPECT(images.size() == 1 && images[0].image);
    Edit move{EditKind::Move, 0, images.front(), {.2, .3}, {.27, .34}};
    auto moved = scan.revised({op(move)});
    auto image = moved->elements(0).at(0);
    EXPECT(std::abs(image.bounds.left - .07) < .001 && std::abs(image.bounds.top - .04) < .001);
    moved->saveEdited(fullPath(L".build\\edit-image.pdf"), true);
    auto removed = moved->revised({op(move), op({EditKind::Remove, 0, image})});
    EXPECT(removed->elements(0).empty() && contains(*removed, 1, L"Observation 0002"));
    removed->saveEdited(fullPath(L".build\\edit-remove.pdf"), true);
    auto pages = sample(L"m03-sizes.pdf");
    Document source(pages);
    auto size = source.size(2);
    Revision changes{op({EditKind::Rotate, 2}), op({EditKind::DeletePage, 1})};
    auto edited = source.revised(changes);
    EXPECT(edited->info().pages == 4 && edited->size(1).w == size.h && edited->size(1).h == size.w);
    EXPECT(contains(*edited, 1, L"Observation 0003"));
    for (int page = 0; page < 4; ++page) {
        Edit note{EditKind::Text, page};
        note.from = {.18, .82};
        note.label.text = L"Marker";
        changes.push_back(op(note));
    }
    edited = edited->revised(changes);
    auto result = fullPath(L".build\\edit-pages.pdf");
    edited->saveEdited(result, true);
    Document saved(result);
    for (int page = 0; page < 4; ++page) {
        auto box = locate(saved, page, L"Marker").bounds;
        EXPECT(std::abs(box.left - .18) < .015 && std::abs(box.bottom - .82) < .015);
    }
    puts("PASS image drag and removal, page rotation, deletion, intrinsic rotations and crop coordinates");
}
void unicode() {
    Document base(sample(L"o01.pdf"));
    Edit text{EditKind::Text, 0};
    text.from = {.15, .81};
    text.label = {L"Café déjà vu", 19, RGB(0, 86, 20), Typeface::Sans};
    Edit arabic = text;
    arabic.from = {.55, .865};
    arabic.label.text = L"مرحبا بالعالم";
    auto edited = base.revised({op(text), op(arabic)});
    auto file = fullPath(L".build\\edit-unicode.pdf");
    edited->saveEdited(file, true);
    Document saved(file);
    EXPECT(contains(saved, 0, text.label.text));
    EXPECT(contains(saved, 0, arabic.label.text));
    puts("PASS Latin accents and Arabic text after reopening");
    arabic.from = {.55, .81};
    auto sameLine = base.revised({op(text), op(arabic)});
    EXPECT(contains(*sameLine, 0, arabic.label.text));
    puts("PASS Arabic next to Latin text");
    auto repeated = fullPath(L".build\\edit-unicode-again.pdf");
    edited->saveEdited(repeated, true);
    Document twice(repeated);
    EXPECT(contains(twice, 0, text.label.text) && contains(twice, 0, arabic.label.text));
    auto original = locate(twice, 0, arabic.label.text);
    Edit replacement{EditKind::Text, 0, original};
    replacement.label = twice.describe(0, original);
    replacement.label.text = L"أهلا وسهلا";
    auto changed = twice.revised({op(replacement)});
    EXPECT(contains(*changed, 0, replacement.label.text));
    changed->saveEdited(fullPath(L".build\\edit-unicode-change.pdf"), true);
    Document verified(fullPath(L".build\\edit-unicode-change.pdf"));
    EXPECT(contains(verified, 0, replacement.label.text));
    puts("PASS repeated Unicode save and changing a previously embedded subset");
}
void preservation() {
    Edit note{EditKind::Text, 0};
    note.from = {.61, .805};
    note.label.text = L"Checked";
    for (auto name : {L"m05-form.pdf", L"m06-annot.pdf", L"m04-links.pdf"}) {
        Document source(sample(name));
        auto spec = locate(source, 0, L"Look for small differences");
        Edit rewrite{EditKind::Text, 0, spec};
        rewrite.label = source.describe(0, spec);
        rewrite.label.text = L"A new observation";
        rewrite.label.face = Typeface::Serif;
        rewrite.label.points = 16;
        auto edited = source.revised({op(rewrite), op(note)});
        auto path = fullPath(std::wstring(L".build\\edit-") + name);
        edited->saveEdited(path, true);
        Document result(path);
        EXPECT(source.info().hasForms == result.info().hasForms);
        EXPECT(source.properties().title == result.properties().title);
        EXPECT(result.info().pages == source.info().pages);
        EXPECT(contains(result, 0, note.label.text) && contains(result, 0, rewrite.label.text));
        EXPECT(!contains(result, 0, L"Look for small differences"));
        EXPECT(source.links(0).size() == result.links(0).size());
        EXPECT(source.children(0).size() == result.children(0).size());
        auto tile = previewTile(1, 0, result.size(0), 0, 612, 792, Purpose::Screen);
        auto before = source.render(tile);
        auto after = result.render(tile);
        auto printed = result.render(previewTile(1, 0, result.size(0), 0, 612, 792, Purpose::Print));
        EXPECT(printed && before->tile.width == 612);
        int difference = 0;
        for (int y = 0; y < 792; ++y) {
            if ((y >= 390 && y <= 445) || (y >= 615 && y <= 655))
                continue;
            for (int x = 0; x < 612; ++x)
                difference += before->pixels[y * 612 + x] != after->pixels[y * 612 + x];
        }
        printf("Pixels changed outside edited lines: %d\n", difference);
        EXPECT(difference < 1200);
    }
    puts("PASS form appearances, stamp, links, outline and unchanged content outside the edited lines");
}
void rotations() {
    Document source(sample(L"m03-sizes.pdf"));
    for (int turn = 0; turn < 4; ++turn) {
        Edit note{EditKind::Text, 1};
        note.viewRotation = turn;
        note.from = rotate(Point{.2, .3}, -turn);
        note.label.text = L"View marker";
        auto edited = source.revised({op(note)});
        auto box = rotate(locate(*edited, 1, note.label.text).bounds, turn);
        EXPECT(std::abs(box.left - .2) < .01 && std::abs(box.bottom - .3) < .01 &&
               box.right > box.left + .05);
    }
    puts("PASS all four view rotations over a page with intrinsic rotation");
}
void safeSave(const fs::path& scratch) {
    Password pass;
    wcscpy(pass.wide.data(), L"leaf");
    Document protectedFile(sample(L"m08-lowres.pdf"), &pass);
    EXPECT(!protectedFile.info().canEdit);
    reject([&] { protectedFile.revised({op({EditKind::Rotate, 0})}); });
    reject([&] { protectedFile.saveEdited((scratch / L"blocked.pdf").wstring(), false); });
    auto original = scratch / L"open.pdf";
    fs::copy_file(sample(L"o01.pdf"), original);
    Document doc(original.wstring());
    fs::rename(original, scratch / L"renamed.pdf");
    fs::copy_file(sample(L"o03.pdf"), original);
    auto edited = doc.revised({op({EditKind::Rotate, 0})});
    EXPECT(edited->info().pages == 1 && edited->size(0).w == 792);
    auto dest = scratch / L"existing.pdf";
    auto alias = scratch / L"alias.pdf";
    fs::create_hard_link(scratch / L"renamed.pdf", alias);
    reject([&] { edited->saveEdited(alias.wstring(), true); });
    std::ofstream(dest) << "keep this file";
    int checks = 0;
    reject([&] { edited->saveEdited(dest.wstring(), true, [&] { return ++checks > 2; }); });
    EXPECT(data(dest) == "keep this file");
    for (auto& file : fs::directory_iterator(scratch))
        EXPECT(file.path().extension() != L".tmp");
    edited->saveEdited(dest.wstring(), true);
    Document saved(dest.wstring());
    EXPECT(saved.size(0).w == 792);
    puts("PASS protected files, source rename, save cancellation, cleanup and retry");
}
void signedFile(const fs::path& scratch) {
    // A placeholder signature dictionary tests the read-only gate only.
    // The viewer does not validate the signature.
    std::string pdf = "%PDF-1.7\n";
    const char* objects[]{
        "<< /Type /Catalog /Pages 2 0 R /AcroForm << /Fields [4 0 R] /SigFlags 3 >> >>",
        "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
        "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] /Resources <<>> /Annots [4 0 R] >>",
        "<< /Type /Annot /Subtype /Widget /FT /Sig /T (Signed) /V 5 0 R /Rect [20 20 100 40] /P 3 0 R >>",
        "<< /Type /Sig /Filter /Adobe.PPKLite /SubFilter /adbe.pkcs7.detached /Contents <0000> /ByteRange [0 "
        "10 16 10] >>"};
    std::string table = "xref\n0 6\n0000000000 65535 f \n";
    int number = 1;
    for (auto obj : objects) {
        char line[48]{};
        snprintf(line, sizeof line, "%010d 00000 n \n", int(pdf.size()));
        table += line;
        pdf += std::to_string(number++) + " 0 obj\n" + obj + "\nendobj\n";
    }
    pdf +=
        table + "trailer\n<< /Size 6 /Root 1 0 R >>\nstartxref\n" + std::to_string(pdf.size()) + "\n%%EOF\n";
    auto path = scratch / L"signature.pdf";
    std::ofstream(path, std::ios::binary) << pdf;
    Document doc(path.wstring());
    EXPECT(!doc.info().canEdit);
    reject([&] { doc.elements(0); });
    reject([&] { doc.revised({op({EditKind::Rotate, 0})}); });
    EXPECT(doc.size(0).w == 612);
    puts("PASS a signature dictionary keeps the document viewable and prevents editing");
}
void limits(const fs::path& scratch) {
    Document large(sample(L"s01-long.pdf"));
    Edit note{EditKind::Text, 1999};
    note.from = {.2, .825};
    note.label.text = L"Final check";
    auto working = large.revised({op(note), op({EditKind::DeletePage, 0})});
    auto path = (scratch / L"long-edit.pdf").wstring();
    working->saveEdited(path, false);
    Document saved(path);
    EXPECT(saved.info().pages == 1999 && contains(saved, 1998, note.label.text));
    EXPECT(contains(saved, 0, L"Observation 0002"));
    note.label.text.assign(maxEditText + 1, L'a');
    reject([&] { large.revised({op(note)}); });
    Revision many(maxEdits + 1, op({EditKind::Rotate, 0}));
    reject([&] { large.revised(many); });
    Document scan(sample(L"s02-scan.pdf"));
    note.page = 0;
    note.label.text = L"Scan note";
    auto edited = scan.revised({op(note)});
    for (int i = 1; i <= 10; ++i)
        EXPECT(edited->render(previewTile(1, i, edited->size(i), 0, 136, 178, Purpose::Screen)));
    EXPECT(contains(*edited, 0, note.label.text));
    puts("PASS 2,000-page edits, history and text limits, 249 MiB scan retains draft after heavy reads");
}
} // namespace
void editorChecks(const fs::path& scratch) {
    textAndInk();
    pageChanges();
    safeSave(scratch);
    signedFile(scratch);
    limits(scratch);
    preservation();
    rotations();
    unicode();
}
