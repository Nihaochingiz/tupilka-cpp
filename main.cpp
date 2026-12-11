#include "bank.hpp"

#include <commdlg.h>
#include <chrono>

using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

namespace {
enum Id { Start = 100, Bank, Back, Import, Save, Next, Again, Answer = 200 };
enum class Page { Setup, Editor, Playing, Review, Done };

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
    std::vector<HWND> controls;
    std::vector<std::wstring> categories;
    std::array<HWND, 6> fields{};
    std::array<std::wstring, 2> names{};
    std::array<int, 2> answers{-1, -1}, scores{};
    std::array<HWND, 2> status{};
    std::array<std::array<HWND, 4>, 2> buttons{};
    std::mt19937 random{std::random_device{}()};
    HWND timer_field{}, topic_box{}, correct_box{}, clock_label{};
    Page page = Page::Setup;
    Clock::time_point deadline{};
    unsigned round = 0;
    int seconds = 20;
    std::wstring topic;
    bool test = false;

    App(HINSTANCE handle, std::filesystem::path storage, bool quiet = false)
        : instance(handle), path(std::move(storage)), bank(built_in(handle)), test(quiet) {
        if (std::filesystem::exists(path)) {
            custom = parse(read_file(path));
            bank.insert(bank.end(), custom.begin(), custom.end());
        }
    }

    HWND add(const wchar_t* type, const std::wstring& text, int x, int y, int w, int h,
             DWORD style = 0, int id = 0, DWORD extended = 0) {
        HWND child = CreateWindowExW(extended, type, text.c_str(), WS_CHILD | WS_VISIBLE | style,
                                    x, y, w, h, window, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                                    instance, nullptr);
        if (!child) throw std::runtime_error("Window control");
        SendMessageW(child, WM_SETFONT, (WPARAM)GetStockObject(DEFAULT_GUI_FONT), TRUE);
        controls.push_back(child);
        return child;
    }

    HWND label(const std::wstring& text, int x, int y, int w, int h = 22, DWORD style = 0) {
        return add(L"STATIC", text, x, y, w, h, style);
    }

    HWND button(const std::wstring& text, int id, int x, int y, int w, int h = 34, DWORD style = 0) {
        return add(L"BUTTON", text, x, y, w, h, WS_TABSTOP | BS_PUSHBUTTON | style, id);
    }

    HWND edit(const std::wstring& text, int limit, int x, int y, int w, DWORD style = 0) {
        auto control = add(L"EDIT", text, x, y, w, 26, WS_TABSTOP | ES_AUTOHSCROLL | style, 0, WS_EX_CLIENTEDGE);
        SendMessageW(control, EM_SETLIMITTEXT, limit, 0);
        return control;
    }

    HWND combo(int x, int y, int w) {
        return add(L"COMBOBOX", L"", x, y, w, 220, WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST);
    }

    static void option(HWND control, const std::wstring& text) {
        SendMessageW(control, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(text.c_str()));
    }

    void clear(Page next) {
        page = next;
        for (auto child : controls) DestroyWindow(child);
        controls.clear();
    }

    void message(const std::wstring& text, UINT flags = MB_ICONINFORMATION) const {
        if (!test) MessageBoxW(window, text.c_str(), L"Tupilka", MB_OK | flags);
    }

    void setup() {
        clear(Page::Setup);
        SetWindowTextW(window, L"Tupilka — викторина для двоих");
        label(L"Tupilka   ·   Викторина для двоих", 28, 24, 760);
        label(L"Левый игрок · Q W E R", 28, 72, 350);
        label(L"Правый игрок · U I O P", 421, 72, 350);
        fields[0] = edit(names[0].empty() ? L"Игрок 1" : names[0], 24, 28, 95, 360);
        fields[1] = edit(names[1].empty() ? L"Игрок 2" : names[1], 24, 421, 95, 360);
        label(L"Тема", 28, 146, 350);
        label(L"Время на ответ от 5 до 180 секунд", 421, 146, 350);
        topic_box = combo(28, 169, 360);
        option(topic_box, L"Все темы · " + std::to_wstring(bank.size()));
        std::set<std::wstring> unique;
        for (const auto& question : bank) unique.insert(question.category);
        categories.assign(unique.begin(), unique.end());
        int selected = 0;
        for (size_t i = 0; i < categories.size(); ++i) {
            option(topic_box, categories[i]);
            if (categories[i] == topic) selected = static_cast<int>(i + 1);
        }
        SendMessageW(topic_box, CB_SETCURSEL, selected, 0);
        timer_field = edit(std::to_wstring(seconds), 3, 421, 169, 140, ES_NUMBER);
        label(L"После показа ответа нажмите Enter или пробел, чтобы продолжить.", 28, 226, 740);
        button(L"Начать матч", Start, 28, 268, 220);
        button(L"Банк вопросов", Bank, 261, 268, 200);
        SetFocus(fields[0]);
    }

    void editor() {
        clear(Page::Editor);
        label(L"Банк вопросов", 28, 24, 700);
        label(L"Категория (существующая или новая)", 28, 65, 700);
        fields[0] = edit(L"", 60, 28, 87, 753);
        label(L"Вопрос", 28, 119, 700);
        fields[1] = edit(L"", 240, 28, 141, 753);
        for (int i = 0; i < 4; ++i) {
            int x = i % 2 ? 421 : 28;
            int y = 175 + (i / 2) * 55;
            label(L"Ответ " + std::to_wstring(i + 1), x, y, 350);
            fields[i + 2] = edit(L"", 100, x, y + 22, 360);
        }
        label(L"Правильный вариант", 28, 294, 240);
        correct_box = combo(28, 316, 120);
        for (int i = 1; i <= 4; ++i) option(correct_box, std::to_wstring(i));
        SendMessageW(correct_box, CB_SETCURSEL, 0, 0);
        button(L"Сохранить вопрос", Save, 28, 368, 200);
        button(L"Импорт TSV", Import, 243, 368, 180);
        button(L"Назад", Back, 438, 368, 140);
        label(L"TSV в UTF-8: категория, вопрос, четыре варианта и номер верного варианта (1–4).",
              28, 427, 740, 44);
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
        Question question{value(fields[0]), value(fields[1]), {},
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
        auto duration = value(timer_field);
        if (duration.empty() || duration.find_first_not_of(L"0123456789") != std::wstring::npos ||
            std::stoi(duration) < 5 || std::stoi(duration) > 180) {
            message(L"Введите время от 5 до 180 секунд.", MB_ICONWARNING);
            return;
        }
        auto first = value(fields[0]), second = value(fields[1]);
        if (first.empty() || second.empty()) {
            message(L"Введите оба имени игроков.", MB_ICONWARNING);
            return;
        }
        names = {first, second};
        seconds = std::stoi(duration);
        auto selected = SendMessageW(topic_box, CB_GETCURSEL, 0, 0);
        topic = selected > 0 ? categories.at(selected - 1) : L"";
        match.clear();
        for (const auto& q : bank) if (topic.empty() || q.category == topic) match.push_back(q);
        std::shuffle(match.begin(), match.end(), random);
        if (match.size() > 30) match.resize(30);
        for (auto& q : match) shuffle_choices(q, random);
        round = 0;
        scores = {};
        play();
    }

    void play() {
        answers = {-1, -1};
        deadline = Clock::now() + std::chrono::seconds(seconds);
        show_question(false);
    }

    void show_question(bool review) {
        clear(review ? Page::Review : Page::Playing);
        SetFocus(window);
        const auto& q = match.at(round);
        label(L"Раунд " + std::to_wstring(round + 1) + L" из " + std::to_wstring(match.size()) +
              L"   ·   " + q.category, 28, 22, 753);
        label(q.prompt, 28, 52, 753, 72, SS_CENTER);
        clock_label = label(review ? L"Правильный ответ: " + q.choices[q.correct] : L"", 28, 123, 753, 38, SS_CENTER);
        constexpr const wchar_t* keys[] = {L"QWER", L"UIOP"};
        for (int side = 0; side < 2; ++side) {
            int x = side ? 421 : 28;
            label(names[side] + L"   ·   " + std::to_wstring(scores[side]) + L" очков", x, 175, 360);
            auto text = review ? (answers[side] < 0 ? L"Время вышло" : answers[side] == q.correct ? L"Верно · +100" : L"Неверно")
                               : L"Выбирайте ответ";
            status[side] = label(text, x, 201, 360);
            for (int n = 0; n < 4; ++n) {
                std::wstring caption = std::wstring(1, keys[side][n]) + L"  " + q.choices[n];
                if (review && n == q.correct) caption = L"✓  " + caption;
                else if (review && n == answers[side]) caption = L"×  " + caption;
                buttons[side][n] = button(caption, Answer + side * 4 + n, x, 228 + n * 57, 360, 51, BS_MULTILINE);
            }
        }
        if (review) {
            button(round + 1 == match.size() ? L"Итоги матча" : L"Следующий раунд",
                   Next, 296, 473, 218);
            label(L"Enter или пробел", 296, 514, 218, 24, SS_CENTER);
        } else tick();
    }

    void tick() {
        if (page != Page::Playing) return;
        auto remaining = std::chrono::ceil<std::chrono::seconds>(deadline - Clock::now()).count();
        if (remaining <= 0) {
            reveal();
            return;
        }
        auto text = std::to_wstring(remaining) + L" с";
        SetWindowTextW(clock_label, text.c_str());
    }

    void reveal() {
        for (int side = 0; side < 2; ++side) {
            if (answers[side] == match[round].correct) scores[side] += 100;
        }
        show_question(true);
    }

    void answer(int side, int choice) {
        if (page != Page::Playing || answers[side] >= 0) return;
        if (Clock::now() >= deadline) {
            reveal();
            return;
        }
        answers[side] = choice;
        if (answers[0] >= 0 && answers[1] >= 0) {
            reveal();
        } else {
            SetWindowTextW(status[side], L"Ответ принят");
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
        label(scores[0] == scores[1] ? L"Ничья" : L"Победитель — " + names[scores[0] > scores[1] ? 0 : 1],
              28, 65, 753, 32, SS_CENTER);
        label(names[0] + L"   " + std::to_wstring(scores[0]) + L" : " +
              std::to_wstring(scores[1]) + L"   " + names[1], 28, 114, 753, 36, SS_CENTER);
        button(L"Сыграть ещё", Again, 296, 180, 218);
    }

    bool key(WPARAM vk, LPARAM flags) {
        if (GetKeyState(VK_CONTROL) < 0 || GetKeyState(VK_MENU) < 0) return false;
        bool repeat = (flags & (1L << 30)) != 0;
        if (page == Page::Review && (vk == VK_RETURN || vk == VK_SPACE)) {
            if (!repeat) next();
            return true;
        }
        auto scan = (flags >> 16) & 255;
        if (page == Page::Playing && ((scan >= 0x10 && scan <= 0x13) || (scan >= 0x16 && scan <= 0x19))) {
            if (!repeat) answer(scan >= 0x16, static_cast<int>(scan - (scan >= 0x16 ? 0x16 : 0x10)));
            return true;
        }
        return false;
    }

    void command(int id) {
        if (id >= Answer && id < Answer + 8) answer((id - Answer) / 4, (id - Answer) % 4);
        switch (id) {
        case Start: start(); break;
        case Bank: editor(); break;
        case Save: save_question(); break;
        case Import: import_questions(); break;
        case Next: next(); break;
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
        if (app && msg == WM_TIMER) { app->tick(); return 0; }
        if (msg == WM_DESTROY) { PostQuitMessage(0); return 0; }
    } catch (const std::exception& error) {
        app->message(L"Операция не выполнена: " + decode(error.what()), MB_ICONERROR);
        return 0;
    }
    return DefWindowProcW(window, msg, w, l);
}

void make_window(App& app) {
    WNDCLASSW type{};
    type.lpfnWndProc = procedure;
    type.hInstance = app.instance;
    type.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    type.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    type.lpszClassName = L"Tupilka";
    if (!RegisterClassW(&type)) throw std::runtime_error("Register window");
    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    RECT rect{0, 0, 810, 555};
    AdjustWindowRect(&rect, style, FALSE);
    if (!CreateWindowW(type.lpszClassName, L"Tupilka", style, CW_USEDEFAULT, CW_USEDEFAULT,
                       rect.right - rect.left, rect.bottom - rect.top, nullptr, nullptr, app.instance, &app))
        throw std::runtime_error("Create window");
    app.setup();
}

int self_test(HINSTANCE instance) {
    auto folder = std::filesystem::temp_directory_path() / (L"tupilka-test-" + std::to_wstring(GetCurrentProcessId()));
    App app(instance, folder / L"questions.tsv", true);
    make_window(app);
    if (app.bank.size() != 100) return 2;
    app.editor();
    const wchar_t* fields[] = {L"Тест", L"Сколько будет 2 + 2?", L"3", L"4", L"5", L"6"};
    for (size_t i = 0; i < app.fields.size(); ++i) SetWindowTextW(app.fields[i], fields[i]);
    SendMessageW(app.correct_box, CB_SETCURSEL, 1, 0);
    app.save_question();
    auto stored = parse(read_file(app.path));
    if (stored.size() != 1 || stored[0].correct != 1 || stored[0].category != L"Тест") return 3;
    auto imported = parse(encode(L"Природа\tУ какого дерева есть жёлуди?\tБерёза\tДуб\tЕль\tРябина\t2\r\n"));
    if (app.append(imported) != 1 || app.append(imported) != 0) return 4;
    app.setup();
    SetWindowTextW(app.timer_field, L"7");
    app.start();
    if (app.match.size() != 30 || app.seconds != 7) return 5;
    app.key('Q', 0x10L << 16);
    app.key('U', 0x16L << 16);
    if (app.page != Page::Review) return 6;
    app.key(VK_RETURN, 0);
    if (app.page != Page::Playing || app.round != 1) return 7;
    app.deadline = Clock::now() - 1s;
    app.tick();
    if (app.page != Page::Review) return 8;
    app.key(VK_SPACE, 0);
    if (app.page != Page::Playing || app.round != 2) return 9;
    DestroyWindow(app.window);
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
