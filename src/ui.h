#pragma once
#include "ids.h"
#include "worker.h"
#include "theme.h"
#include <commctrl.h>
#include <shellapi.h>
#include <oleacc.h>
#include <map>
#include <set>
#include <unordered_map>

namespace pdf {
inline constexpr wchar_t frameClass[] = L"LightweightPDFViewer.Window.1";
inline constexpr UINT requestWork = WM_APP + 14;
inline constexpr UINT_PTR settleTimer = 1;
enum class Panel { Hidden, Pages, Outline };

struct Fonts {
    HFONT normal{}, strong{}, icons{}, heading{};
    void rebuild(int dpi);
    void clear();
    ~Fonts() { clear(); }
};
struct Search {
    std::wstring query;
    bool backwards{}, exactCase{}, active{}, wrapped{}, incomplete{};
    int start{}, page{}, offset = -1, boundary = -1, examined{};
    std::wstring hint;
    std::unique_ptr<Match> match;
};
struct Selection {
    int page = -1, anchor = -1, first = -1, after = -1;
    Point origin{}, cursor{};
    bool dragging{}, moved{};
    std::unique_ptr<PageText> data;
    bool valid() const { return data && first >= 0 && first < after && size_t(after) <= data->value.size(); }
};
struct OutlineRow {
    HTREEITEM row{};
    Destination target;
    bool loaded{}, waiting{};
};
struct FileDetails {
    DocumentInfo info;
    Properties metadata;
    Size size;
    int page{};
    bool known{};
};
enum class Leave { Stay, Open, Reload, Close, Exit };
enum class EditTask { None, Revise, Save, Inspect };
struct Editor {
    bool active{};
    int tool = C_PICK;
    EditTask task{};
    Revision past, future, nextFuture;
    Revision pendingMarks;
    std::shared_ptr<const Edit> saved;
    Leave afterSave{};
    std::wstring nextPath, savedPath;
    int objectsPage = -1, requestedPage = -1, selectedPage = -1;
    int selectStep{};
    Id request{};
    std::vector<Element> objects;
    Element selected, hover;
    std::optional<Edit> gesture;
    bool waitingPick{}, released{}, doubleClick{};
    COLORREF ink = RGB(0, 96, 200), marker = RGB(255, 224, 40);
    float width = 2;
    TextSpec newText;
    bool busy() const { return task != EditTask::None; }
    bool drawing() const { return task == EditTask::Revise && !pendingMarks.empty(); }
    std::shared_ptr<const Edit> head() const { return past.empty() ? nullptr : past.back(); }
    bool dirty() const { return head() != saved; }
};

std::wstring controlText(HWND handle);
void setText(HWND control, const std::wstring& s);
void alert(HWND owner, const std::wstring& msg, UINT icon = MB_ICONWARNING);
bool toClipboard(HWND owner, std::wstring_view text);
std::wstring pickFile(HWND owner, bool save, const std::wstring& suggested = {});
std::unique_ptr<Password> askPassword(HWND owner, bool retry);
void showText(HWND owner, const PageText& text);
void showInfo(HWND owner, const FileDetails& details);
void showPreferences(HWND owner, Preferences& prefs, Settings& settings);
void simpleDialog(HWND owner, int id);
bool editTextDialog(HWND owner, TextSpec& value);
bool penDialog(HWND owner, COLORREF& color, float& width, bool marker);
int savePrompt(HWND owner);
bool confirmPageRemoval(HWND owner, int page);
HDC printDialog(HWND owner, const DocumentInfo& doc, int page, PrintPlan& plan);
void openFolder(const std::wstring& path);
void newWindow();
void drawLabel(HDC dc, HFONT font, COLORREF color, RECT rect, std::wstring_view text,
               UINT flags = DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
void fill(HDC dc, RECT r, COLORREF color);
void rounded(HDC dc, RECT r, int radius, COLORREF color);
void outline(HDC dc, RECT r, COLORREF color);

class Window {
    friend struct UiTest;
    HWND hwnd{}, canvas{}, tips{};
    HMENU menu{};
    IAccPropServices* acc{};
    Theme colors;
    Fonts fonts;
    MenuStyle menuStyle;
    HICON illustration{};
    int dpi = 96, barH{}, findH{}, statusH{}, sideW{}, top{};
    bool creating = true, repositioning{}, changingEdit{}, closingApp{}, full{}, hand{}, findBar{},
         cancelPending{}, trackingMenu{}, themePending{};
    WINDOWPLACEMENT original{sizeof(WINDOWPLACEMENT)};
    LONG_PTR originalStyle{};
    int hovered = 0;
    Panel panel = Panel::Hidden;
    Panel lastPanel = Panel::Pages;
    std::map<int, std::wstring> tooltips;
    std::vector<std::wstring> recentPaths;
    Preferences prefs;
    Settings settings;
    uint64_t openedEpoch{};
    std::wstring message, hoverText;
    bool taskCancel{};
    bool engineClosed{};
    EngineThread engine;
    FileThread io;
    Pending pending;
    Kind running = Kind::Close;
    Id nextId{}, openingId{}, textId{}, navigationId{};
    Version gen;
    Phase phase = Phase::Empty;
    DocumentInfo doc;
    std::wstring openingPath;
    bool reload{}, retry{};
    int openingPage{};
    Layout layout;
    History history;
    Search find;
    Selection selection;
    Editor editor;
    Cache pages{pageBudget}, thumbs{thumbBudget};
    int edge = tileSize;
    bool moving{}, renderPending{}, prefetched{};
    std::set<int> badPages, badThumbs;
    std::map<int, std::vector<Link>> links;
    std::map<int, OutlineRow> tree;
    bool outlineReady{};
    int hoverPage = -1, waitingClick = -1;
    Point clickAt{};
    bool panning{};
    Point lastMouse{};
    int wheelDelta{}, wheelZoom{};
    std::wstring ioStatus;
    bool stoppingSearch{};
    std::set<int> namedThumbs;
    std::map<int, std::wstring> accessibleNames;

    HWND item(int id) const { return GetDlgItem(hwnd, id); }
    int unit(int logical) const { return MulDiv(logical, dpi, 96); }
    bool loaded() const { return bool(doc.source); }
    bool ready() const { return phase == Phase::Ready && loaded(); }
    Point center() const { return {layout.width * .5, layout.height * .5}; }
    void refreshTheme(ThemeMode mode);
    void setDpi(int scale);
    void createControls();
    void placeControls();
    void paintFrame(HDC dc);
    void drawButton(const DRAWITEMSTRUCT& item);
    void drawThumb(const DRAWITEMSTRUCT& item);
    void name(HWND child, const std::wstring& value, LONG sub = CHILDID_SELF);
    void syncControls(bool resetFields = false);
    void refreshMenu();
    void updateRecent();
    void updateStatus();
    void status(std::wstring text);
    void focusField(int id);
    void setPanel(Panel p);
    void ensureCurrentThumb();
    void showFind(bool show);
    void fullscreen();
    void beginOpen(std::wstring path, bool fromReload = false);
    void openWith(std::unique_ptr<Password> pass);
    void openAnswer(Answer& a);
    void cancelOpen();
    void saveState(bool saveWindow);
    void close(bool exit);
    void closeFinished();
    void resetDocument();
    void cancelTask();
    void startCopy();
    bool guardEdits(Leave action, const std::wstring& path = {});
    void saveDraft(Leave action = Leave::Stay, const std::wstring& path = {});
    void saveDraftTo(std::wstring target, Leave action = Leave::Stay, const std::wstring& path = {});
    void updateDraftTitle();
    void revise(Edit change);
    void applyRevision(Revision past, Revision future, int page);
    void editAnswer(Answer& answer);
    void editCommand(int id);
    bool editEnabled(int id) const;
    std::wstring editHint() const;
    void selectTool(int tool);
    void requestElements(int page);
    void cycleObject(int direction);
    void nudgeObject(int key, bool large);
    Element elementAt(int page, Point uv) const;
    void editHover(Point at);
    void editDown(Point at, bool doubleClick);
    void editMove(Point at);
    void editUp(Point at);
    void beginPick();
    void completeGesture();
    void cancelGesture();
    void paintEditor(HDC dc, int page);
    void startPrint();
    void finishIo();
    void command(int id);
    void commitField(int id);
    void escape();
    void enqueue(Job job);
    void pump();
    std::optional<Job> visibleJob();
    std::optional<Job> backgroundJob();
    void completed();
    void onJob(Answer& a);
    void onFailure(Answer& a);
    void navigate(int target, bool remember = true);
    void goHistory(bool forward);
    void goDestination(const Destination& dest);
    void loadBranch(int parent);
    void addBookmarks(Answer& a);
    void notify(NMHDR* header);
    void requestText(TextUse purpose, int page);
    void selectedText(Answer& a);
    void copySelected();
    void search(bool backwards);
    void nextSearch();
    void found(Answer& a);
    void cancelSearch(bool remove);
    void paintCanvas(HDC dc, RECT dirty);
    void paintPage(HDC dc, int index, RECT dirty);
    void paintMarks(HDC dc, int index);
    void scrollbars();
    void scroll(double x, double y);
    void scrollCommand(int bar, int op);
    void wheel(WPARAM keys, LPARAM point, bool horizontal);
    void changed(bool interactive = false);
    void resizeCanvas();
    void changeView(ViewOptions options, Point pivot);
    void zoom(int steps, Point pivot);
    void updateHover(Point at);
    const Link* linkAt(int page, Point at) const;
    void mouseDown(Point p, bool middle);
    void mouseMove(Point p);
    void mouseUp(Point p);
    void adjustSelection();
    void clearSelection();
    void redraw() {
        if (canvas)
            InvalidateRect(canvas, nullptr, FALSE);
    }
    LRESULT documentMessage(HWND h, UINT msg, WPARAM w, LPARAM l);
    static LRESULT CALLBACK documentProc(HWND h, UINT msg, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR data);
    static LRESULT CALLBACK controlProc(HWND h, UINT msg, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR data);

  public:
    explicit Window(HWND h) : hwnd(h), engine(h), io(h) {}
    Window(const Window&) = delete;
    ~Window();
    void initial(const std::wstring& path);
    bool keyboard(MSG& msg);
    LRESULT handle(UINT msg, WPARAM w, LPARAM l);
};
} // namespace pdf
