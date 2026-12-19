#include "bank.hpp"
#include "theme.hpp"

#include <commdlg.h>
#include <commctrl.h>
#include <chrono>
#include <xinput.h>
#include <map>

using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

namespace {
enum Id { Start = 100, Bank, Back, Import, Save, Next, Again, Fullscreen, ToggleTheme, OpenTopics, ApplyTopics, AllTopics, Answer = 200, Combo = 300, PlayerCount, TopicList };
constexpr int MaxPlayers = 4;
constexpr int AnswerHeight = 55;
constexpr size_t QuestionsPerCategory = 30;
constexpr std::array<WORD, 4> GamepadAnswers{XINPUT_GAMEPAD_A, XINPUT_GAMEPAD_B,
                                            XINPUT_GAMEPAD_X, XINPUT_GAMEPAD_Y};
constexpr int AppIconResource = 1;
constexpr int UpdatePlayers = WM_APP + 1;
constexpr int LayoutWidth = 880;
constexpr int LayoutHeight = 626;
constexpr int TopicRowHeight = 45;
constexpr DWORD WindowStyle = WS_OVERLAPPEDWINDOW;

struct Child {
    HWND handle;
    RECT bounds;
};
constexpr std::array<const wchar_t*, MaxPlayers> Keys{L"QWER", L"UIOP", L"ASDF", L"JKL;"};
constexpr std::array<int, MaxPlayers> Scans{0x10, 0x16, 0x1e, 0x24};
constexpr std::array<COLORREF, MaxPlayers> PlayerInk{theme::Deep, theme::Rose, RGB(8, 109, 91), RGB(149, 77, 12)};
constexpr std::array<COLORREF, MaxPlayers> PlayerTint{theme::Soft, theme::Pink, RGB(229, 248, 239), RGB(255, 242, 222)};
constexpr std::array<COLORREF, MaxPlayers> PlayerLine{theme::Line, RGB(236, 206, 225), RGB(184, 225, 214), RGB(237, 211, 176)};
enum class Page { Setup, Topics, Editor, Playing, Review, Done };

struct Card {
    RECT bounds;
    COLORREF fill, border;
    int radius;
    bool header;
};

struct Label {
    RECT bounds;
    std::wstring text;
    theme::Text style;
    COLORREF color;
    UINT align;
    COLORREF winter_ink;
};

std::wstring value(HWND control) {
    auto length = GetWindowTextLengthW(control);
    std::wstring result(length + 1, L'\0');
    GetWindowTextW(control, result.data(), length + 1);
    result.resize(length);
    return trim(result);
}

struct App {
    HINSTANCE instance;
    HWND window = nullptr;
    std::filesystem::path path;
    std::vector<Question> bank, custom, match;
    theme::Assets assets;
    std::vector<Child> controls;
    int offset_x = 0, offset_y = 0;
    bool fullscreen = false;
    bool winter = false;
    std::filesystem::path settings() const { return path.parent_path() / L"settings.ini"; }

    const wchar_t* theme_caption() const {
        return winter ? L"Обычная тема · F9" : L"Новогодняя тема · F9";
    }

    void toggle_theme() {
        winter = !winter;
        if (auto control = GetDlgItem(window, ToggleTheme)) SetWindowTextW(control, theme_caption());
        RedrawWindow(window, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
        std::error_code error;
        std::filesystem::create_directories(path.parent_path(), error);
        if (error || !WritePrivateProfileStringW(L"UI", L"Winter", winter ? L"1" : L"0", settings().c_str()))
            message(L"Не удалось сохранить выбор оформления.", MB_ICONWARNING);
    }
    LONG_PTR windowed_style = WindowStyle;
    WINDOWPLACEMENT saved_placement{sizeof(WINDOWPLACEMENT), 0, 0, {}, {}, {}};
    HDC back_dc = nullptr;
    HBITMAP back_bitmap = nullptr;
    HGDIOBJ original_bitmap = nullptr;
    int back_width = 0, back_height = 0;
    std::vector<Card> cards;
    std::vector<Label> labels;
    std::vector<std::wstring> categories;
    std::set<std::wstring> topic_selection;
    std::array<HWND, 6> fields{};
    std::array<std::wstring, MaxPlayers> names{};
    std::array<int, MaxPlayers> answers{}, scores{};
    std::array<WORD, MaxPlayers> previous_gamepads{};
    int player_count = 2;
    std::array<size_t, MaxPlayers> status{};
    std::array<std::array<HWND, 4>, MaxPlayers> buttons{};
    std::mt19937 random{std::random_device{}()};
    HWND timer_field{}, length_field{}, topic_box{}, correct_box{}, count_box{};
    size_t clock_label{};
    Page page = Page::Setup;
    Clock::time_point deadline{};
    unsigned round = 0;
    int seconds = 20;
    std::wstring timer_draft = L"20";
    std::wstring length_draft;
    bool test = false;

    App(HINSTANCE handle, std::filesystem::path storage, bool quiet = false)
        : instance(handle), path(std::move(storage)), bank(built_in(handle)), test(quiet) {
        winter = GetPrivateProfileIntW(L"UI", L"Winter", 0, settings().c_str()) != 0;
        if (std::filesystem::exists(path)) {
            custom = parse(read_file(path));
            bank.insert(bank.end(), custom.begin(), custom.end());
        }
    }

    ~App() {
        if (back_dc) {
            SelectObject(back_dc, original_bitmap);
            DeleteObject(back_bitmap);
            DeleteDC(back_dc);
        }
    }

    RECT screen_rect(const RECT& logical) const {
        return {offset_x + assets.pixels(logical.left), offset_y + assets.pixels(logical.top),
                offset_x + assets.pixels(logical.right), offset_y + assets.pixels(logical.bottom)};
    }

    void invalidate(const RECT& logical) const {
        const auto pixels = screen_rect(logical);
        InvalidateRect(window, &pixels, FALSE);
    }

    void layout(int width, int height) {
        if (width <= 0 || height <= 0) return;
        auto retired = assets.set_scale(std::min(width / double(LayoutWidth), height / double(LayoutHeight)));
        offset_x = (width - assets.pixels(LayoutWidth)) / 2;
        offset_y = (height - assets.pixels(LayoutHeight)) / 2;
        for (const auto& child : controls) {
            const auto rect = screen_rect(child.bounds);
            SendMessageW(child.handle, WM_SETFONT, reinterpret_cast<WPARAM>(assets.font(theme::Text::Body)), FALSE);
            const auto id = GetDlgCtrlID(child.handle);
            if (id == Combo || id == PlayerCount) {
                SendMessageW(child.handle, CB_SETITEMHEIGHT, static_cast<WPARAM>(-1), assets.pixels(32));
                SendMessageW(child.handle, CB_SETITEMHEIGHT, 0, assets.pixels(23));
            } else if (id == TopicList) {
                SendMessageW(child.handle, LB_SETITEMHEIGHT, 0, assets.pixels(TopicRowHeight));
            }
            MoveWindow(child.handle, rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top, TRUE);
        }
        for (auto font : retired) if (font) DeleteObject(font);
        InvalidateRect(window, nullptr, FALSE);
    }

    void set_window_icons(UINT dpi) const {
        const auto icon = MAKEINTRESOURCEW(AppIconResource);
        const auto large = LoadImageW(instance, icon, IMAGE_ICON, GetSystemMetricsForDpi(SM_CXICON, dpi),
                                      GetSystemMetricsForDpi(SM_CYICON, dpi), LR_SHARED);
        const auto small = LoadImageW(instance, icon, IMAGE_ICON, GetSystemMetricsForDpi(SM_CXSMICON, dpi),
                                      GetSystemMetricsForDpi(SM_CYSMICON, dpi), LR_SHARED);
        if (large) SendMessageW(window, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(large));
        if (small) SendMessageW(window, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(small));
    }

    void toggle_fullscreen() {
        if (!fullscreen) {
            saved_placement.length = sizeof(saved_placement);
            if (!GetWindowPlacement(window, &saved_placement)) return;
            MONITORINFO monitor{sizeof(MONITORINFO), {}, {}, 0};
            if (!GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &monitor)) return;
            fullscreen = true;
            windowed_style = GetWindowLongPtrW(window, GWL_STYLE);
            SetWindowLongPtrW(window, GWL_STYLE, windowed_style & ~WS_OVERLAPPEDWINDOW);
            const auto& rect = monitor.rcMonitor;
            SetWindowPos(window, nullptr, rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top,
                         SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
        } else {
            fullscreen = false;
            const bool was_visible = IsWindowVisible(window);
            SetWindowLongPtrW(window, GWL_STYLE, windowed_style);
            auto placement = saved_placement;
            if (!was_visible) placement.showCmd = SW_HIDE;
            SetWindowPlacement(window, &placement);
            SetWindowPos(window, nullptr, 0, 0, 0, 0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
        }
        if (const auto control = GetDlgItem(window, Fullscreen)) {
            SetWindowTextW(control, fullscreen ? L"Выйти из полного экрана" : L"На весь экран");
            InvalidateRect(control, nullptr, TRUE);
        }
    }

    HWND add(const wchar_t* type, const std::wstring& text, int x, int y, int w, int h,
             DWORD style = 0, int id = 0, DWORD extended = 0) {
        const RECT bounds{x, y, x + w, y + h};
        const auto rect = screen_rect(bounds);
        HWND child = CreateWindowExW(extended, type, text.c_str(), WS_CHILD | WS_VISIBLE | style,
                                    rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top, window, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                                    instance, nullptr);
        if (!child) throw std::runtime_error("Window control");
        SendMessageW(child, WM_SETFONT, reinterpret_cast<WPARAM>(assets.font(theme::Text::Body)), TRUE);
        controls.push_back({child, bounds});
        return child;
    }

    void card(int x, int y, int w, int h, COLORREF fill = theme::White,
              COLORREF border = theme::Line, int radius = 20, bool header = false) {
        cards.push_back({{x, y, x + w, y + h}, fill, border, radius, header});
    }

    size_t label(const std::wstring& text, int x, int y, int w, int h = 22,
                 theme::Text font = theme::Text::Body, COLORREF color = theme::Ink, UINT align = DT_LEFT | DT_WORDBREAK,
                 COLORREF winter_ink = CLR_INVALID) {
        labels.push_back({{x, y, x + w, y + h}, text, font, color, align, winter_ink});
        return labels.size() - 1;
    }

    void update_label(size_t id, const std::wstring& text) {
        if (labels[id].text == text) return;
        labels[id].text = text;
        invalidate(labels[id].bounds);
    }

    void title(const std::wstring& name, const std::wstring& description) {
        card(26, 22, 828, 116, theme::Soft, CLR_INVALID, 24, true);
        label(name, 49, 39, 776, 54, theme::Text::Title, theme::Deep, DT_LEFT, theme::White);
        label(description, 51, 98, 530, 24, theme::Text::Body, theme::Muted, DT_LEFT, theme::White);
    }

    void fullscreen_button(int y) {
        button(fullscreen ? L"Выйти из полного экрана" : L"На весь экран",
               Fullscreen, 582, y, 250, 42);
    }

    HWND button(const std::wstring& text, int id, int x, int y, int w, int h = 44, DWORD style = 0) {
        return add(L"BUTTON", text, x, y, w, h, WS_TABSTOP | BS_OWNERDRAW | style, id);
    }

    HWND edit(const std::wstring& text, int limit, int x, int y, int w, DWORD style = 0) {
        card(x, y, w, 38, theme::Input, theme::Line, 10);
        auto control = add(L"EDIT", text, x + 10, y + 9, w - 20, 23, WS_TABSTOP | ES_AUTOHSCROLL | style);
        SendMessageW(control, EM_SETLIMITTEXT, limit, 0);
        return control;
    }

    void paint(HDC target) {
        RECT client{};
        GetClientRect(window, &client);
        if (client.right <= 0 || client.bottom <= 0) return;
        if (!back_dc) back_dc = CreateCompatibleDC(target);
        if (!back_dc) return;
        if (back_width != client.right || back_height != client.bottom) {
            const auto bitmap = CreateCompatibleBitmap(target, client.right, client.bottom);
            if (!bitmap) return;
            const auto old = SelectObject(back_dc, bitmap);
            if (back_bitmap) DeleteObject(back_bitmap);
            else original_bitmap = old;
            back_bitmap = bitmap;
            back_width = client.right;
            back_height = client.bottom;
        }
        {
            Gdiplus::Graphics graphics(back_dc);
            graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
            if (winter) theme::snowfall(graphics, client, assets);
            else graphics.Clear(theme::color(theme::Page));
            for (const auto& item : cards) {
                const bool header = winter && item.header;
                const bool scene = header && page != Page::Playing && page != Page::Review;
                theme::rounded(graphics, screen_rect(item.bounds), assets.pixels(item.radius),
                               header ? RGB(8, 41, 61) : item.fill,
                               header ? RGB(119, 190, 196) : item.border,
                               scene ? assets.scene.get() : nullptr);
            }
            if (page == Page::Playing) {
                RECT track{223, 180, 657, 188};
                theme::rounded(graphics, screen_rect(track), assets.pixels(4), theme::Soft);
                auto fraction = std::clamp(std::chrono::duration<double>(deadline - Clock::now()).count() / seconds, 0.0, 1.0);
                track.right = track.left + static_cast<LONG>(434 * fraction);
                theme::rounded(graphics, screen_rect(track), assets.pixels(4), winter ? RGB(235, 159, 45) : theme::Violet);
            }
        }
        for (const auto& item : labels) {
            auto ink = winter && item.winter_ink != CLR_INVALID ? item.winter_ink : item.color;
            theme::draw_text(back_dc, assets, item.text, screen_rect(item.bounds), item.style, ink, item.align);
        }
        BitBlt(target, 0, 0, client.right, client.bottom, back_dc, 0, 0, SRCCOPY);
    }

    void draw_button(const DRAWITEMSTRUCT& item) const {
        COLORREF fill = theme::Violet, ink = theme::White, border = CLR_INVALID;
        auto id = item.CtlID;
        if (id == Bank || id == Back || id == Import || id == Next ||
            id == Fullscreen || id == OpenTopics || id == AllTopics) {
            fill = theme::Soft;
            ink = theme::Deep;
            if (id == Fullscreen || id == Next) border = theme::Line;
        }
        if (id == ToggleTheme) {
            fill = (item.itemState & ODS_SELECTED) ? theme::Soft : theme::White;
            ink = theme::Deep;
            border = RGB(197, 181, 238);
        }
        if (id >= Answer && id < Answer + MaxPlayers * 4) {
            unsigned side = (id - Answer) / 4;
            int choice = static_cast<int>((id - Answer) % 4);
            fill = PlayerTint[side];
            ink = PlayerInk[side];
            border = PlayerLine[side];
            if (page == Page::Review && choice == match[round].correct) {
                fill = theme::Mint;
                ink = theme::Green;
                border = RGB(164, 220, 187);
            } else if (page == Page::Review && choice == answers[side]) {
                fill = theme::Incorrect;
                ink = theme::White;
                border = theme::Error;
            } else if (item.itemState & ODS_DISABLED) {
                ink = theme::Muted;
            }
        }
        if (id == Start && (item.itemState & ODS_DISABLED)) {
            fill = theme::Input;
            ink = theme::Muted;
            border = theme::Line;
        }
        if ((item.itemState & ODS_SELECTED) && fill == theme::Violet) fill = theme::Deep;
        auto rect = item.rcItem;
        auto background = CreateSolidBrush(id == Fullscreen && page == Page::Playing ? (winter ? RGB(17, 83, 97) : theme::Page) : theme::White);
        FillRect(item.hDC, &rect, background);
        DeleteObject(background);
        {
            Gdiplus::Graphics graphics(item.hDC);
            graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
            --rect.right;
            --rect.bottom;
            theme::rounded(graphics, rect, assets.pixels(12), fill, border);
            if (item.itemState & ODS_FOCUS) {
                InflateRect(&rect, -assets.pixels(3), -assets.pixels(3));
                theme::rounded(graphics, rect, assets.pixels(8), fill, ink);
            }
        }
        auto caption = value(item.hwndItem);
        rect = item.rcItem;
        InflateRect(&rect, -assets.pixels(11), 0);
        const bool isAnswer = id >= Answer && id < Answer + MaxPlayers * 4;
        UINT flags = isAnswer ? DT_LEFT | DT_WORDBREAK : DT_CENTER | DT_SINGLELINE;
        if (id == OpenTopics) {
            RECT chevron{rect.right - assets.pixels(25), rect.top, rect.right, rect.bottom};
            theme::draw_text(item.hDC, assets, L"▾", chevron, theme::Text::Strong, ink,
                             DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            rect.right = chevron.left - assets.pixels(6);
            flags = DT_LEFT | DT_WORDBREAK | DT_EDITCONTROL | DT_END_ELLIPSIS;
        }
        auto font = isAnswer && caption.size() > (player_count > 2 ? 42u : 65u) ? theme::Text::Caption : theme::Text::Strong;
        auto height = theme::draw_text(item.hDC, assets, caption, rect, font, ink, flags | DT_CALCRECT);
        if (isAnswer) {
            for (auto smaller : {theme::Text::Caption, theme::Text::Compact, theme::Text::Small}) {
                if (height <= rect.bottom - rect.top) break;
                font = smaller;
                height = theme::draw_text(item.hDC, assets, caption, rect, font, ink, flags | DT_CALCRECT);
            }
        }
        rect.top += std::max<LONG>(0, (rect.bottom - rect.top - height) / 2);
        theme::draw_text(item.hDC, assets, caption, rect, font, ink, flags);
    }

    void draw_topic(const DRAWITEMSTRUCT& item) const {
        if (item.itemID >= categories.size()) return;
        const auto px = [this](int value) { return assets.pixels(value); };
        const bool selected = (item.itemState & ODS_SELECTED) != 0;
        const bool focused = (item.itemState & ODS_FOCUS) != 0;
        const auto bounds = item.rcItem;
        FillRect(item.hDC, &bounds, static_cast<HBRUSH>(GetStockObject(WHITE_BRUSH)));
        const auto middle = (bounds.top + bounds.bottom) / 2;
        RECT row{bounds.left + px(2), bounds.top + px(2), bounds.right - px(3), bounds.bottom - px(2)};
        RECT check{row.left + px(10), middle - px(9), row.left + px(28), middle + px(9)};
        RECT badge{row.right - px(66), middle - px(12), row.right - px(10), middle + px(12)};
        {
            Gdiplus::Graphics graphics(item.hDC);
            graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
            theme::rounded(graphics, row, px(8), selected ? theme::Soft : theme::White,
                           selected || focused ? theme::Violet : theme::Line);
            theme::rounded(graphics, check, px(4), selected ? theme::Violet : theme::White,
                           selected ? theme::Violet : theme::Muted);
            theme::rounded(graphics, badge, px(12), selected ? theme::White : theme::Input);
        }
        if (selected) {
            theme::draw_text(item.hDC, assets, L"✓", check, theme::Text::Strong, theme::White,
                             DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
        const auto& category = categories[item.itemID];
        RECT name{check.right + px(10), row.top, badge.left - px(10), row.bottom};
        const auto font = selected ? theme::Text::Strong : theme::Text::Body;
        const auto ink = selected ? theme::Deep : theme::Ink;
        constexpr UINT format = DT_LEFT | DT_WORDBREAK | DT_EDITCONTROL | DT_END_ELLIPSIS;
        const auto height = theme::draw_text(item.hDC, assets, category, name, font, ink, format | DT_CALCRECT);
        name.top += std::max<LONG>(0, (name.bottom - name.top - height) / 2);
        theme::draw_text(item.hDC, assets, category, name, font, ink, format);
        theme::draw_text(item.hDC, assets, std::to_wstring(item.itemData), badge, theme::Text::Caption,
                         selected ? theme::Deep : theme::Muted, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        if (focused && !(item.itemState & ODS_NOFOCUSRECT)) {
            InflateRect(&row, -px(3), -px(3));
            DrawFocusRect(item.hDC, &row);
        }
    }

    static LRESULT CALLBACK combo_paint(HWND control, UINT msg, WPARAM w, LPARAM l,
                                        UINT_PTR id, DWORD_PTR data) {
        if (msg == WM_NCDESTROY) RemoveWindowSubclass(control, combo_paint, id);
        if (msg != WM_PAINT && msg != WM_PRINTCLIENT) {
            auto result = DefSubclassProc(control, msg, w, l);
            if (msg == CB_SETCURSEL || msg == WM_SETFOCUS || msg == WM_KILLFOCUS ||
                msg == WM_KEYUP || msg == WM_LBUTTONUP) InvalidateRect(control, nullptr, FALSE);
            return result;
        }
        PAINTSTRUCT context{};
        auto dc = msg == WM_PAINT ? BeginPaint(control, &context) : reinterpret_cast<HDC>(w);
        const auto& assets = *reinterpret_cast<const theme::Assets*>(data);
        RECT rect{};
        GetClientRect(control, &rect);
        FillRect(dc, &rect, static_cast<HBRUSH>(GetStockObject(WHITE_BRUSH)));
        {
            Gdiplus::Graphics graphics(dc);
            graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
            --rect.right;
            --rect.bottom;
            theme::rounded(graphics, rect, assets.pixels(10), theme::Input, GetFocus() == control ? theme::Violet : theme::Line);
            Gdiplus::Pen chevron(theme::color(theme::Deep), static_cast<float>(1.8 * assets.scale));
            float x = static_cast<float>(rect.right - assets.pixels(17)), y = rect.bottom / 2.0f;
            float dx = static_cast<float>(assets.pixels(4)), dy = static_cast<float>(assets.pixels(2));
            Gdiplus::PointF points[] = {{x - dx, y - dy}, {x, y + dy}, {x + dx, y - dy}};
            graphics.DrawLines(&chevron, points, 3);
        }
        auto selected = SendMessageW(control, CB_GETCURSEL, 0, 0);
        if (selected != CB_ERR) {
            auto length = SendMessageW(control, CB_GETLBTEXTLEN, selected, 0);
            if (length != CB_ERR) {
                std::wstring caption(length + 1, L'\0');
                SendMessageW(control, CB_GETLBTEXT, selected, reinterpret_cast<LPARAM>(caption.data()));
                caption.resize(length);
                rect.left += assets.pixels(11);
                rect.right -= assets.pixels(29);
                theme::draw_text(dc, assets, caption, rect, theme::Text::Body, theme::Ink,
                                 DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
            }
        }
        if (msg == WM_PAINT) EndPaint(control, &context);
        return 0;
    }

    HWND combo(int x, int y, int w, int id = Combo) {
        auto control = add(L"COMBOBOX", L"", x, y, w, 220, WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST, id);
        SendMessageW(control, CB_SETITEMHEIGHT, static_cast<WPARAM>(-1), assets.pixels(32));
        SendMessageW(control, CB_SETITEMHEIGHT, 0, assets.pixels(23));
        SetWindowSubclass(control, combo_paint, 1, reinterpret_cast<DWORD_PTR>(&assets));
        return control;
    }

    static void option(HWND control, const std::wstring& text) {
        SendMessageW(control, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(text.c_str()));
    }

    void clear(Page next) {
        page = next;
        for (const auto& child : controls) DestroyWindow(child.handle);
        controls.clear();
        cards.clear();
        labels.clear();
        InvalidateRect(window, nullptr, FALSE);
    }

    void message(const std::wstring& text, UINT flags = MB_ICONINFORMATION) const {
        if (!test) MessageBoxW(window, text.c_str(), L"Tupilka", MB_OK | flags);
    }

    size_t available_questions() const {
        return static_cast<size_t>(std::count_if(bank.begin(), bank.end(),
            [this](const Question& question) { return topic_selection.contains(question.category); }));
    }

    void setup() {
        clear(Page::Setup);
        SetWindowTextW(window, L"Tupilka — викторина");
        title(L"Tupilka", L"Викторина для одного–четырёх игроков на одном экране");
        card(26, 155, 828, 407);
        button(theme_caption(), ToggleTheme, 592, 166, 240, 40);
        label(L"Настройки матча", 48, 172, 520, 34, theme::Text::Heading);
        label(L"Игроков", 48, 223, 125, 23, theme::Text::Strong);
        label(L"Темы матча", 197, 223, 302, 23, theme::Text::Strong);
        label(L"Время ответа, с", 515, 223, 130, 23, theme::Text::Strong);
        label(L"Вопросов на матч", 662, 223, 170, 23, theme::Text::Strong);
        count_box = combo(48, 247, 126, PlayerCount);
        for (int i = 1; i <= MaxPlayers; ++i) option(count_box, std::to_wstring(i));
        SendMessageW(count_box, CB_SETCURSEL, player_count - 1, 0);
        std::wstring topic_label = L"Выбрать темы";
        if (topic_selection.size() == 1) topic_label = *topic_selection.begin();
        else if (!topic_selection.empty()) topic_label = L"Выбрано тем: " + std::to_wstring(topic_selection.size());
        button(topic_label, OpenTopics, 197, 246, 300, 54);
        timer_field = edit(timer_draft, 3, 515, 247, 128, ES_NUMBER);
        label(L"От 5 до 180 секунд", 515, 288, 132, 19, theme::Text::Caption, theme::Muted);
        length_field = edit(length_draft, 8, 662, 247, 170, ES_NUMBER);
        auto available = available_questions();
        auto automatic = std::min(available, topic_selection.size() * QuestionsPerCategory);
        if (automatic) {
            auto placeholder = L"Авто: " + std::to_wstring(automatic);
            SendMessageW(length_field, EM_SETCUEBANNER, FALSE, reinterpret_cast<LPARAM>(placeholder.c_str()));
            label(L"Доступно: " + std::to_wstring(available), 662, 288, 170, 19, theme::Text::Caption, theme::Muted);
        }
        for (int i = 0; i < player_count; ++i) {
            int x = i % 2 ? 450 : 48;
            int y = 316 + (i / 2) * 70;
            std::wstring keys;
            for (const auto* key = Keys[i]; *key; ++key) {
                if (!keys.empty()) keys += L" ";
                keys += *key;
            }
            auto name = L"Игрок " + std::to_wstring(i + 1);
            label(name + L"  ·  " + keys, x, y, 380, 23, theme::Text::Strong, PlayerInk[i]);
            fields[i] = edit(names[i].empty() ? name : names[i], 24, x, y + 24, 382);
        }
        auto launch = button(L"Начать матч", Start, 48, 492, 238, 45);
        EnableWindow(launch, !topic_selection.empty());
        button(L"Банк вопросов", Bank, 301, 492, 200, 45);
        fullscreen_button(494);
        label(L"Enter или пробел — следующий раунд после показа ответа", 48, 581, 780, 24,
              theme::Text::Caption, theme::Muted, DT_LEFT, theme::White);
        SetFocus(count_box);
    }

    void remember_setup() {
        for (int i = 0; i < player_count; ++i) names[i] = value(fields[i]);
        timer_draft = value(timer_field);
        length_draft = value(length_field);
    }

    void update_players() {
        if (page != Page::Setup) return;
        auto requested = SendMessageW(count_box, CB_GETCURSEL, 0, 0) + 1;
        if (requested < 1 || requested > MaxPlayers || requested == player_count) return;
        remember_setup();
        player_count = static_cast<int>(requested);
        setup();
    }

    void topics() {
        remember_setup();
        clear(Page::Topics);
        title(L"Темы матча", L"Нажимайте на темы, чтобы добавить их в матч или убрать");
        card(26, 155, 828, 427);
        std::map<std::wstring, size_t> counts;
        for (const auto& q : bank) ++counts[q.category];
        categories.clear();
        topic_box = add(L"LISTBOX", L"", 48, 175, 784, 324,
                        WS_TABSTOP | WS_VSCROLL | LBS_MULTIPLESEL | LBS_NOINTEGRALHEIGHT
                            | LBS_OWNERDRAWFIXED | LBS_HASSTRINGS,
                        TopicList);
        SendMessageW(topic_box, LB_SETITEMHEIGHT, 0, assets.pixels(TopicRowHeight));
        for (const auto& [category, count] : counts) {
            auto item = SendMessageW(topic_box, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(category.c_str()));
            if (item == LB_ERR || item == LB_ERRSPACE) continue;
            categories.push_back(category);
            SendMessageW(topic_box, LB_SETITEMDATA, item, static_cast<LPARAM>(count));
            if (topic_selection.contains(category))
                SendMessageW(topic_box, LB_SETSEL, TRUE, item);
        }
        button(L"Применить", ApplyTopics, 48, 516, 207);
        button(L"Выбрать все", AllTopics, 272, 516, 166);
        button(L"Назад", Back, 688, 516, 144);
        SetFocus(topic_box);
    }

    void apply_topics() {
        std::set<std::wstring> selection;
        for (size_t i = 0; i < categories.size(); ++i)
            if (SendMessageW(topic_box, LB_GETSEL, i, 0) > 0) selection.insert(categories[i]);
        if (selection.empty()) {
            message(L"Выберите хотя бы одну тему.", MB_ICONWARNING);
            return;
        }
        topic_selection = std::move(selection);
        setup();
    }

    void build_match(size_t limit = 0) {
        if (!limit) limit = topic_selection.size() * QuestionsPerCategory;
        std::map<std::wstring, std::vector<Question>> groups;
        for (const auto& question : bank) {
            if (topic_selection.contains(question.category))
                groups[question.category].push_back(question);
        }
        std::vector<std::vector<Question>*> order;
        for (auto& [category, questions] : groups) {
            std::shuffle(questions.begin(), questions.end(), random);
            order.push_back(&questions);
        }
        match.clear();
        while (!order.empty() && match.size() < limit) {
            std::shuffle(order.begin(), order.end(), random);
            for (auto* questions : order) {
                match.push_back(std::move(questions->back()));
                questions->pop_back();
                if (match.size() == limit) break;
            }
            std::erase_if(order, [](const auto* questions) { return questions->empty(); });
        }
        for (auto& q : match) shuffle_choices(q, random);
    }

    int panel_width() const { return player_count == 1 ? 540 : (828 - 16 * (player_count - 1)) / player_count; }
    int panel_x(int player) const { return player_count == 1 ? 170 : 26 + player * (panel_width() + 16); }

    void editor() {
        clear(Page::Editor);
        title(L"Банк вопросов", L"Добавьте свой вопрос или загрузите вопросы из TSV");
        card(26, 154, 828, 434);
        label(L"Категория", 48, 172, 780, 23, theme::Text::Strong);
        fields[0] = edit(L"", 60, 48, 196, 784);
        label(L"Вопрос", 48, 242, 780, 23, theme::Text::Strong);
        fields[1] = edit(L"", 240, 48, 266, 784);
        for (int i = 0; i < 4; ++i) {
            int x = i % 2 ? 453 : 48;
            int y = 313 + (i / 2) * 65;
            label(L"Ответ " + std::to_wstring(i + 1), x, y, 375, 22, theme::Text::Strong);
            fields[i + 2] = edit(L"", 100, x, y + 22, 379);
        }
        label(L"Правильный вариант", 48, 452, 285, 23, theme::Text::Strong);
        correct_box = combo(48, 477, 200);
        for (int i = 1; i <= 4; ++i) option(correct_box, std::to_wstring(i));
        SendMessageW(correct_box, CB_SETCURSEL, 0, 0);
        button(L"Сохранить вопрос", Save, 48, 526, 238);
        button(L"Импорт TSV", Import, 301, 526, 200);
        button(L"Назад", Back, 704, 526, 128);
        SetFocus(fields[0]);
    }

    size_t append(const std::vector<Question>& incoming) {
        std::set<std::wstring> prompts;
        for (const auto& q : bank) prompts.insert(q.prompt);
        auto updated = custom;
        for (const auto& q : incoming) {
            if (prompts.insert(q.prompt).second) updated.push_back(q);
        }
        const auto count = updated.size() - custom.size();
        if (count) {
            save_bank(path, updated);
            bank.insert(bank.end(), updated.end() - count, updated.end());
            custom = std::move(updated);
        }
        return count;
    }

    void save_question() {
        Question question{canonical_category(value(fields[0])), value(fields[1]), {},
                          static_cast<int>(SendMessageW(correct_box, CB_GETCURSEL, 0, 0))};
        for (int i = 0; i < 4; ++i) question.choices[i] = value(fields[i + 2]);
        if (!valid(question)) {
            message(L"Заполните категорию, вопрос и четыре разных ответа.", MB_ICONWARNING);
            return;
        }
        if (append({question})) {
            for (size_t i = 1; i < fields.size(); ++i) SetWindowTextW(fields[i], L"");
            message(L"Вопрос сохранён.");
            SetFocus(fields[1]);
        } else message(L"Такая формулировка уже есть.");
    }

    void import_questions() {
        wchar_t selected[32768]{};
        OPENFILENAMEW dialog{};
        dialog.lStructSize = sizeof(dialog);
        dialog.hwndOwner = window;
        dialog.lpstrFile = selected;
        dialog.nMaxFile = ARRAYSIZE(selected);
        dialog.lpstrFilter = L"Вопросы TSV (*.tsv;*.txt)\0*.tsv;*.txt\0Все файлы\0*.*\0";
        dialog.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
        if (!GetOpenFileNameW(&dialog)) return;
        auto count = append(parse(read_file(selected)));
        message(L"Добавлено вопросов: " + std::to_wstring(count));
    }

    void start() {
        if (topic_selection.empty()) return;
        auto duration = value(timer_field);
        if (duration.empty() || duration.find_first_not_of(L"0123456789") != std::wstring::npos ||
            std::stoi(duration) < 5 || std::stoi(duration) > 180) {
            message(L"Введите время от 5 до 180 секунд.", MB_ICONWARNING);
            return;
        }
        for (int i = 0; i < player_count; ++i) {
            names[i] = value(fields[i]);
            if (names[i].empty()) {
                message(L"Введите имена всех игроков.", MB_ICONWARNING);
                return;
            }
        }
        auto requested = value(length_field);
        size_t limit = 0;
        if (!requested.empty()) {
            auto available = available_questions();
            if (requested.size() <= 8 && requested.find_first_not_of(L"0123456789") == std::wstring::npos)
                limit = std::stoul(requested);
            if (limit == 0 || limit > available) {
                message(L"Введите количество вопросов от 1 до " + std::to_wstring(available) + L".", MB_ICONWARNING);
                SetFocus(length_field);
                return;
            }
        }
        seconds = std::stoi(duration);
        timer_draft = duration;
        length_draft = requested;
        build_match(limit);
        round = 0;
        scores = {};
        play();
    }

    void play() {
        answers.fill(-1);
        deadline = Clock::now() + std::chrono::seconds(seconds);
        show_question(false);
    }

    void show_question(bool review) {
        clear(review ? Page::Review : Page::Playing);
        SetFocus(window);
        const auto& q = match.at(round);
        card(26, 22, 828, 181, theme::Soft, CLR_INVALID, 24, true);
        label(L"Раунд " + std::to_wstring(round + 1) + L" из " + std::to_wstring(match.size()) +
              L"   ·   " + q.category, 52, 39, 776, 24, theme::Text::Strong, theme::Deep, DT_CENTER, theme::White);
        label(q.prompt, 54, 72, 772, 76, q.prompt.size() > 115 ? theme::Text::Body : theme::Text::Heading,
              theme::Ink, DT_CENTER | DT_WORDBREAK, theme::White);
        clock_label = label(review ? L"Правильный ответ: " + q.choices[q.correct] : L"", 53, 147, 774, 38,
                            theme::Text::Strong, review ? theme::Green : theme::Deep, DT_CENTER | DT_WORDBREAK, RGB(255, 225, 160));
        for (int side = 0; side < player_count; ++side) {
            int x = panel_x(side);
            int width = panel_width();
            card(x, 210, width, 331);
            label(names[side], x + 13, 216, width - 26, 31, theme::Text::Heading, PlayerInk[side], DT_SINGLELINE | DT_END_ELLIPSIS);
            card(x + 13, 247, 96, 25, PlayerTint[side], CLR_INVALID, 12);
            label(std::to_wstring(scores[side]) + L" очков", x + 13, 251, 96, 20, theme::Text::Caption, PlayerInk[side], DT_CENTER);
            auto text = review ? (answers[side] < 0 ? L"Время вышло" : answers[side] == q.correct ? L"Верно · +100" : L"✕ Неправильно")
                               : L"Выбирайте ответ";
            const bool wrong = review && answers[side] >= 0 && answers[side] != q.correct;
            status[side] = label(text, x + 13, 276, width - 26, 21,
                                 wrong ? theme::Text::Strong : theme::Text::Caption,
                                 wrong ? theme::Error : theme::Muted);
            for (int n = 0; n < 4; ++n) {
                std::wstring caption = std::wstring(1, Keys[side][n]) + L"   " + q.choices[n];
                if (review && n == q.correct) caption = L"✓  " + caption;
                else if (review && n == answers[side]) caption = L"×  " + caption;
                buttons[side][n] = button(caption, Answer + side * 4 + n, x + 12, 298 + n * (AnswerHeight + 4), width - 24, AnswerHeight);
            }
        }
        if (review) {
            card(26, 545, 828, 55);
            label(L"Enter, пробел или Start на Xbox", 49, 561, 470, 24, theme::Text::Body, theme::Muted);
            button(round + 1 == match.size() ? L"Итоги матча" : L"Следующий раунд",
                   Next, 566, 551, 266, 43);
        } else {
            label(L"Xbox: A, B, X, Y — варианты по порядку", 49, 561, 510, 24,
                  theme::Text::Caption, theme::Muted, DT_LEFT, theme::White);
            fullscreen_button(551);
            tick();
        }
    }

    void use_gamepad_buttons(const std::array<WORD, MaxPlayers>& current, bool focused) {
        const auto phase = page;
        for (int side = 0; side < MaxPlayers; ++side) {
            const auto pressed = static_cast<WORD>(current[side] & ~previous_gamepads[side]);
            previous_gamepads[side] = current[side];
            if (!focused || side >= player_count) continue;
            if (phase == Page::Review && (pressed & XINPUT_GAMEPAD_START)) next();
            if (phase != Page::Playing) continue;
            auto choice = std::find_if(GamepadAnswers.begin(), GamepadAnswers.end(),
                [pressed](WORD button) { return (pressed & button) != 0; });
            if (choice != GamepadAnswers.end()) answer(side, static_cast<int>(choice - GamepadAnswers.begin()));
        }
    }

    void poll_gamepads() {
        std::array<WORD, MaxPlayers> buttons{};
        for (DWORD i = 0; i < buttons.size(); ++i) {
            XINPUT_STATE state{};
            if (XInputGetState(i, &state) == ERROR_SUCCESS) buttons[i] = state.Gamepad.wButtons;
        }
        use_gamepad_buttons(buttons, GetForegroundWindow() == window);
    }

    void tick() {
        if (page != Page::Playing) return;
        auto remaining = std::chrono::ceil<std::chrono::seconds>(deadline - Clock::now()).count();
        if (remaining <= 0) {
            reveal();
            return;
        }
        auto text = std::to_wstring(remaining) + L" с";
        update_label(clock_label, text);
        RECT progress{222, 179, 659, 190};
        invalidate(progress);
    }

    void reveal() {
        for (int side = 0; side < player_count; ++side) {
            if (answers[side] == match[round].correct) scores[side] += 100;
        }
        show_question(true);
    }

    void answer(int side, int choice) {
        if (page != Page::Playing || side >= player_count || answers[side] >= 0) return;
        if (Clock::now() >= deadline) {
            reveal();
            return;
        }
        answers[side] = choice;
        if (std::all_of(answers.begin(), answers.begin() + player_count, [](int answer) { return answer >= 0; })) {
            reveal();
        } else {
            update_label(status[side], L"Ответ принят");
            for (auto control : buttons[side]) EnableWindow(control, FALSE);
        }
    }

    void next() {
        if (page != Page::Review) return;
        if (++round < match.size()) {
            play();
            return;
        }
        clear(Page::Done);
        title(L"Итоги матча", L"Сыграйте ещё раз с новым набором вопросов");
        card(26, 160, 828, 233);
        auto highest = *std::max_element(scores.begin(), scores.begin() + player_count);
        std::wstring leaders;
        int ties = 0;
        for (int i = 0; i < player_count; ++i) {
            if (scores[i] != highest) continue;
            if (ties++) leaders += L", ";
            leaders += names[i];
        }
        auto heading = player_count == 1 ? L"Ваш результат" : (ties == 1 ? L"Победитель — " : L"Ничья · ") + leaders;
        label(heading, 52, 179, 776, 63, theme::Text::Heading, theme::Deep, DT_CENTER | DT_WORDBREAK);
        for (int side = 0; side < player_count; ++side) {
            int x = panel_x(side);
            int width = panel_width();
            card(x + 11, 248, width - 22, 112, PlayerTint[side], CLR_INVALID, 15);
            label(names[side], x + 16, 266, width - 32, 26, theme::Text::Strong, PlayerInk[side], DT_CENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            label(std::to_wstring(scores[side]) + L" очков", x + 16, 309, width - 32, 36, theme::Text::Heading, PlayerInk[side], DT_CENTER);
        }
        card(26, 414, 828, 72);
        button(L"Сыграть ещё", Again, 311, 427, 258, 46);
    }

    bool key(WPARAM vk, LPARAM flags) {
        if (GetKeyState(VK_CONTROL) < 0 || GetKeyState(VK_MENU) < 0) return false;
        bool repeat = (flags & (1L << 30)) != 0;
        if (vk == VK_F9) {
            if (!repeat) toggle_theme();
            return true;
        }
        if (vk == VK_F11 || (fullscreen && vk == VK_ESCAPE)) {
            if (!repeat) toggle_fullscreen();
            return true;
        }
        if (page == Page::Review && (vk == VK_RETURN || vk == VK_SPACE)) {
            if (!repeat) next();
            return true;
        }
        if (page != Page::Playing) return false;
        int scan = static_cast<int>((flags >> 16) & 255);
        for (int side = 0; side < player_count; ++side) {
            int choice = scan - Scans[side];
            if (choice >= 0 && choice < 4) {
                if (!repeat) answer(side, choice);
                return true;
            }
        }
        return false;
    }

    void command(int id) {
        if (id >= Answer && id < Answer + MaxPlayers * 4) answer((id - Answer) / 4, (id - Answer) % 4);
        switch (id) {
        case Start: start(); break;
        case Bank: remember_setup(); editor(); break;
        case OpenTopics: topics(); break;
        case ApplyTopics: apply_topics(); break;
        case AllTopics: SendMessageW(topic_box, LB_SETSEL, TRUE, -1); break;
        case Save: save_question(); break;
        case Import: import_questions(); break;
        case Next: next(); break;
        case ToggleTheme: toggle_theme(); break;
        case Fullscreen: toggle_fullscreen(); break;
        case Back:
        case Again: setup(); break;
        }
    }
};

LRESULT CALLBACK procedure(HWND window, UINT msg, WPARAM w, LPARAM l) {
    if (msg == WM_NCCREATE) {
        auto app = static_cast<App*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
        app->window = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(app));
    }
    auto app = reinterpret_cast<App*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    try {
        if (app && msg == WM_COMMAND && HIWORD(w) == BN_CLICKED && LOWORD(w)) {
            app->command(LOWORD(w));
            return 0;
        }
        if (app && msg == WM_SIZE) {
            if (w != SIZE_MINIMIZED) app->layout(LOWORD(l), HIWORD(l));
            return 0;
        }
        if (app && msg == WM_DPICHANGED) {
            app->set_window_icons(LOWORD(w));
            MONITORINFO monitor{sizeof(MONITORINFO), {}, {}, 0};
            const auto suggested = *reinterpret_cast<const RECT*>(l);
            const auto screen = MonitorFromRect(&suggested, MONITOR_DEFAULTTONEAREST);
            const auto rect = app->fullscreen && GetMonitorInfoW(screen, &monitor) ? monitor.rcMonitor : suggested;
            SetWindowPos(window, nullptr, rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top,
                         SWP_NOACTIVATE | SWP_NOZORDER);
            return 0;
        }
        if (app && msg == WM_GETMINMAXINFO && !app->fullscreen) {
            auto bounds = reinterpret_cast<MINMAXINFO*>(l);
            auto dpi = GetDpiForWindow(window);
            if (!dpi) dpi = USER_DEFAULT_SCREEN_DPI;
            RECT minimum{0, 0, MulDiv(580, dpi, USER_DEFAULT_SCREEN_DPI), MulDiv(415, dpi, USER_DEFAULT_SCREEN_DPI)};
            AdjustWindowRectExForDpi(&minimum, WindowStyle, FALSE, 0, dpi);
            bounds->ptMinTrackSize = {minimum.right - minimum.left, minimum.bottom - minimum.top};
            return 0;
        }
        if (app && msg == WM_PAINT) {
            PAINTSTRUCT context{};
            auto dc = BeginPaint(window, &context);
            app->paint(dc);
            EndPaint(window, &context);
            return 0;
        }
        if (app && msg == WM_PRINTCLIENT) { app->paint(reinterpret_cast<HDC>(w)); return 0; }
        if (app && msg == WM_ERASEBKGND) return 1;
        if (app && msg == UpdatePlayers) { app->update_players(); return 0; }
        if (app && msg == WM_COMMAND && (LOWORD(w) == Combo || LOWORD(w) == PlayerCount)) {
            auto control = reinterpret_cast<HWND>(l);
            auto change = HIWORD(w) == CBN_SELCHANGE;
            if (change) InvalidateRect(control, nullptr, FALSE);
            if (LOWORD(w) == PlayerCount &&
                (HIWORD(w) == CBN_SELENDOK || (change && !SendMessageW(control, CB_GETDROPPEDSTATE, 0, 0))))
                PostMessageW(window, UpdatePlayers, 0, 0);
            return 0;
        }
        if (app && msg == WM_DRAWITEM) {
            const auto& item = *reinterpret_cast<DRAWITEMSTRUCT*>(l);
            if (item.CtlType == ODT_LISTBOX && item.CtlID == TopicList) {
                app->draw_topic(item);
                return TRUE;
            }
            if (item.CtlType == ODT_BUTTON) {
                app->draw_button(item);
                return TRUE;
            }
        }
        if (app && msg == WM_CTLCOLORLISTBOX && GetDlgCtrlID(reinterpret_cast<HWND>(l)) == TopicList) {
            return reinterpret_cast<LRESULT>(GetStockObject(WHITE_BRUSH));
        }
        if (app && (msg == WM_CTLCOLOREDIT || msg == WM_CTLCOLORLISTBOX)) {
            auto dc = reinterpret_cast<HDC>(w);
            SetBkColor(dc, theme::Input);
            SetTextColor(dc, theme::Ink);
            return reinterpret_cast<LRESULT>(app->assets.field);
        }
        if (app && msg == WM_TIMER) {
            if (w == 1) app->tick();
            if (w == 2) app->poll_gamepads();
            return 0;
        }
        if (msg == WM_DESTROY) { PostQuitMessage(0); return 0; }
    } catch (const std::exception& error) {
        app->message(L"Операция не выполнена: " + decode(error.what()), MB_ICONERROR);
        return 0;
    }
    return DefWindowProcW(window, msg, w, l);
}

void make_window(App& app) {
    WNDCLASSEXW type{};
    type.cbSize = sizeof(type);
    type.lpfnWndProc = procedure;
    type.hInstance = app.instance;
    const auto icon = MAKEINTRESOURCEW(AppIconResource);
    type.hIcon = LoadIconW(app.instance, icon);
    type.hIconSm = static_cast<HICON>(LoadImageW(app.instance, icon, IMAGE_ICON,
        GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_SHARED));
    type.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    type.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    type.lpszClassName = L"Tupilka";
    if (!RegisterClassExW(&type)) throw std::runtime_error("Register window");
    const auto dpi = GetDpiForSystem();
    RECT work{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    const auto ratio = std::min({dpi / double(USER_DEFAULT_SCREEN_DPI),
                                std::max(580L, work.right - work.left - 80) / double(LayoutWidth),
                                std::max(415L, work.bottom - work.top - 100) / double(LayoutHeight)});
    RECT rect{0, 0, static_cast<LONG>(LayoutWidth * ratio), static_cast<LONG>(LayoutHeight * ratio)};
    AdjustWindowRectExForDpi(&rect, WindowStyle, FALSE, 0, dpi);
    if (!CreateWindowW(type.lpszClassName, L"Tupilka", WindowStyle, CW_USEDEFAULT, CW_USEDEFAULT,
                       rect.right - rect.left, rect.bottom - rect.top, nullptr, nullptr, app.instance, &app))
        throw std::runtime_error("Create window");
    RECT client{};
    GetClientRect(app.window, &client);
    app.set_window_icons(GetDpiForWindow(app.window));
    app.layout(client.right, client.bottom);
    app.setup();
}

int self_test(HINSTANCE instance) {
    auto folder = std::filesystem::temp_directory_path() / (L"tupilka-test-" + std::to_wstring(GetCurrentProcessId()));
    App app(instance, folder / L"questions.tsv", true);
    make_window(app);
    if (app.bank.size() != 956) return 2;
    std::set<std::wstring> built_in_topics;
    for (const auto& question : app.bank) built_in_topics.insert(question.category);
    if (built_in_topics.size() != 32 || built_in_topics.contains(L"IT для всех") ||
        !built_in_topics.contains(L"IT · Системы, сети и безопасность") ||
        !built_in_topics.contains(L"IT · Разработка и технологии") || !built_in_topics.contains(L"Вопросы для нежных дам") ||
        !built_in_topics.contains(L"Новый год") || !built_in_topics.contains(L"Рождество")) return 2;
    for (const auto& topic : built_in_topics) {
        app.topic_selection = {topic};
        app.build_match();
        std::set<std::wstring> distinct;
        for (const auto& question : app.match) {
            if (question.category != topic) return 30;
            distinct.insert(question.prompt);
        }
        if (distinct.size() != (topic.starts_with(L"IT · ") ? 20u : 30u)) return 31;
    }
    app.topic_selection = {L"IT · Системы, сети и безопасность", L"IT · Разработка и технологии"};
    app.build_match();
    if (app.match.size() != 40) return 39;
    app.player_count = MaxPlayers;
    auto dc = GetDC(app.window);
    RECT bounds{0, 0, app.assets.pixels(app.panel_width() - 46), app.assets.pixels(AnswerHeight)};
    bool fits = true;
    for (const auto& q : app.match) {
        for (const auto& choice : q.choices) {
            int height = theme::draw_text(dc, app.assets, L"✓  W   " + choice, bounds, theme::Text::Small,
                                          theme::Ink, DT_CALCRECT | DT_WORDBREAK);
            if (!height || height > bounds.bottom) fits = false;
        }
    }
    ReleaseDC(app.window, dc);
    if (!fits) return 40;
    app.player_count = 2;
    app.topic_selection.clear();
    if (!app.assets.scene || app.assets.scene->GetLastStatus() != Gdiplus::Ok) return 36;
    app.command(ToggleTheme);
    if (!app.winter || !App(instance, app.path, true).winter) return 37;
    auto surface = CreateCompatibleDC(nullptr);
    app.paint(surface);
    DeleteDC(surface);
    if (app.assets.scene->GetLastStatus() != Gdiplus::Ok) return 41;
    if (!GetClassLongPtrW(app.window, GCLP_HICON) || !GetClassLongPtrW(app.window, GCLP_HICONSM) ||
        !SendMessageW(app.window, WM_GETICON, ICON_BIG, 0) ||
        !SendMessageW(app.window, WM_GETICON, ICON_SMALL, 0)) return 23;
    if (!AreDpiAwarenessContextsEqual(GetWindowDpiAwarenessContext(app.window), DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2))
        return 11;
    auto first_font = app.assets.font(theme::Text::Title);
    LOGFONTW old_font{}, new_font{};
    GetObjectW(first_font, sizeof(old_font), &old_font);
    SetWindowPos(app.window, nullptr, 0, 0, 1430, 1050, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    GetObjectW(app.assets.font(theme::Text::Title), sizeof(new_font), &new_font);
    if (std::abs(new_font.lfHeight) <= std::abs(old_font.lfHeight) &&
        app.assets.scale < 1.5) return 12;
    auto start = GetDlgItem(app.window, Start);
    RECT control{};
    GetClientRect(start, &control);
    if (control.right != app.assets.pixels(48 + 238) - app.assets.pixels(48)) return 13;
    RECT before{}, full{}, restored{};
    GetWindowRect(app.window, &before);
    app.key(VK_F11, 0);
    GetWindowRect(app.window, &full);
    MONITORINFO monitor{sizeof(MONITORINFO), {}, {}, 0};
    GetMonitorInfoW(MonitorFromWindow(app.window, MONITOR_DEFAULTTONEAREST), &monitor);
    if (!app.fullscreen || (GetWindowLongPtrW(app.window, GWL_STYLE) & WS_CAPTION) ||
        !EqualRect(&full, &monitor.rcMonitor)) return 14;
    app.key(VK_ESCAPE, 0);
    GetWindowRect(app.window, &restored);
    if (app.fullscreen || !(GetWindowLongPtrW(app.window, GWL_STYLE) & WS_MAXIMIZEBOX) ||
        !EqualRect(&before, &restored)) return 15;
    app.editor();
    const wchar_t* fields[] = {L"Вопросы для настоящих женщин", L"Сколько будет 2 + 2?", L"3", L"4", L"5", L"6"};
    for (size_t i = 0; i < app.fields.size(); ++i) SetWindowTextW(app.fields[i], fields[i]);
    SendMessageW(app.correct_box, CB_SETCURSEL, 1, 0);
    app.save_question();
    auto stored = parse(read_file(app.path));
    if (stored.size() != 1 || stored[0].correct != 1 || stored[0].category != L"Вопросы для нежных дам") return 3;
    auto imported = parse(encode(L"вопросы для настоящих женщин\tУ какого дерева есть жёлуди?\tБерёза\tДуб\tЕль\tРябина\t2\r\n"));
    if (imported.size() != 1 || imported[0].category != L"Вопросы для нежных дам") return 34;
    if (app.append(imported) != 1 || app.append(imported) != 0) return 4;
    app.setup();
    if (IsWindowEnabled(GetDlgItem(app.window, Start))) return 18;
    app.start();
    if (app.page != Page::Setup) return 19;
    app.topics();
    if (SendMessageW(app.topic_box, LB_GETSELCOUNT, 0, 0) != 0) return 20;
    const auto normal_row = SendMessageW(app.topic_box, LB_GETITEMHEIGHT, 0, 0);
    if (normal_row != app.assets.pixels(TopicRowHeight)) return 32;
    RECT topic_window{};
    GetWindowRect(app.window, &topic_window);
    SetWindowPos(app.window, nullptr, 0, 0, 640, 495, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    const auto compact_row = SendMessageW(app.topic_box, LB_GETITEMHEIGHT, 0, 0);
    if (compact_row != app.assets.pixels(TopicRowHeight) || compact_row >= normal_row) return 33;
    SetWindowPos(app.window, nullptr, 0, 0, topic_window.right - topic_window.left,
                 topic_window.bottom - topic_window.top, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    for (size_t i = 0; i < app.categories.size(); ++i) {
        const auto& category = app.categories[i];
        if (category == L"Кино и сериалы" || category == L"Еда и напитки" ||
            category == L"Русское кино и сериалы" || category == L"Кухня народов мира")
            SendMessageW(app.topic_box, LB_SETSEL, TRUE, i);
    }
    app.apply_topics();
    if (app.topic_selection.size() != 4) return 16;
    app.build_match();
    std::map<std::wstring, int> category_counts;
    std::set<std::wstring> prompts;
    for (const auto& q : app.match) {
        ++category_counts[q.category];
        prompts.insert(q.prompt);
    }
    if (prompts.size() != 120 || category_counts.size() != 4 ||
        !std::all_of(category_counts.begin(), category_counts.end(),
            [](const auto& entry) { return entry.second == QuestionsPerCategory; })) return 17;
    std::set<std::wstring> group_topics;
    for (size_t i = 0; i < app.match.size(); ++i) {
        if (i % app.topic_selection.size() == 0) group_topics.clear();
        if (!group_topics.insert(app.match[i].category).second) return 35;
    }
    app.topics();
    if (SendMessageW(app.topic_box, LB_GETSELCOUNT, 0, 0) != 4) return 21;
    SendMessageW(app.topic_box, LB_SETSEL, FALSE, -1);
    for (size_t i = 0; i < app.categories.size(); ++i)
        if (app.categories[i] == L"Ностальгия по 2000-м") SendMessageW(app.topic_box, LB_SETSEL, TRUE, i);
    app.apply_topics();
    app.build_match();
    if (app.match.size() != 30 || !std::all_of(app.match.begin(), app.match.end(),
        [](const Question& q) { return q.category == L"Ностальгия по 2000-м"; })) return 24;
    app.topics();
    app.command(AllTopics);
    app.apply_topics();
    if (app.topic_selection.size() != app.categories.size()) return 22;
    for (int count = 1; count <= MaxPlayers; ++count) {
        app.setup();
        SendMessageW(app.count_box, CB_SETCURSEL, count - 1, 0);
        app.update_players();
        SetWindowTextW(app.timer_field, L"7");
        SetWindowTextW(app.length_field, L"37");
        app.start();
        if (app.match.size() != 37 || app.seconds != 7 || app.player_count != count) return 5;
        auto deadline = app.deadline;
        bool winter = app.winter;
        app.key(VK_F9, 0);
        if (app.winter == winter || app.deadline != deadline || app.page != Page::Playing) return 38;
        auto correct = app.match[0].correct;
        for (int side = 0; side < count; ++side) {
            if (app.page != Page::Playing) return 6;
            app.key(0, static_cast<LPARAM>(Scans[side] + correct) << 16);
        }
        if (app.page != Page::Review ||
            !std::all_of(app.scores.begin(), app.scores.begin() + count, [](int score) { return score == 100; })) return 7;
        app.key(VK_RETURN, 0);
        if (app.page != Page::Playing || app.round != 1) return 8;
        app.deadline = Clock::now() - 1s;
        app.tick();
        if (app.page != Page::Review) return 9;
        app.key(VK_SPACE, 0);
        if (app.page != Page::Playing || app.round != 2) return 10;
    }
    app.player_count = 1;
    app.setup();
    app.start();
    const auto correct = app.match[0].correct;
    const auto wrong = (correct + 1) % 4;
    app.use_gamepad_buttons({GamepadAnswers[wrong]}, false);
    if (app.answers[0] != -1) return 25;
    app.use_gamepad_buttons({}, true);
    app.use_gamepad_buttons({GamepadAnswers[wrong]}, true);
    if (app.page != Page::Review || app.answers[0] != wrong || app.scores[0] != 0 ||
        app.labels[app.status[0]].text != L"✕ Неправильно") return 26;
    app.use_gamepad_buttons({static_cast<WORD>(XINPUT_GAMEPAD_START | GamepadAnswers[wrong])}, true);
    if (app.page != Page::Playing || app.round != 1 || app.answers[0] != -1) return 27;
    app.use_gamepad_buttons({static_cast<WORD>(XINPUT_GAMEPAD_START | GamepadAnswers[wrong])}, true);
    if (app.answers[0] != -1) return 28;
    app.use_gamepad_buttons({}, true);
    app.use_gamepad_buttons({GamepadAnswers[app.match[1].correct]}, true);
    if (app.page != Page::Review || app.scores[0] != 100) return 29;
    DestroyWindow(app.window);
    std::filesystem::remove(app.settings());
    std::filesystem::remove(app.path);
    std::filesystem::remove(folder);
    return 0;
}
}  // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR args, int show) {
    try {
        if (std::wstring(args) == L"--self-test") return self_test(instance);
        HANDLE single = CreateMutexW(nullptr, FALSE, L"Local\\TupilkaDesktop");
        if (!single || GetLastError() == ERROR_ALREADY_EXISTS) {
            if (single) CloseHandle(single);
            MessageBoxW(nullptr, L"Tupilka уже открыта.", L"Tupilka", MB_OK);
            return 0;
        }
        App app(instance, local_bank());
        make_window(app);
        ShowWindow(app.window, show);
        SetTimer(app.window, 1, 125, nullptr);
        SetTimer(app.window, 2, 16, nullptr);
        MSG msg{};
        while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
            if (msg.message == WM_KEYDOWN && app.key(msg.wParam, msg.lParam)) continue;
            if (IsDialogMessageW(app.window, &msg)) continue;
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        CloseHandle(single);
        return static_cast<int>(msg.wParam);
    } catch (const std::exception& error) {
        if (std::wstring(args) != L"--self-test")
            MessageBoxW(nullptr, (L"Не удалось запустить игру: " + decode(error.what())).c_str(), L"Tupilka", MB_OK | MB_ICONERROR);
        return 1;
    }
}
