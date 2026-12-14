#pragma once

#include <windows.h>
#include <shlobj.h>

#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <random>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

struct Question {
    std::wstring category, prompt;
    std::array<std::wstring, 4> choices;
    int correct = 0;
};

inline constexpr auto Header = L"category\tquestion\tanswer1\tanswer2\tanswer3\tanswer4\tcorrect";

inline std::wstring trim(const std::wstring& value) {
    auto from = value.find_first_not_of(L" \t\r\n");
    if (from == std::wstring::npos) return {};
    return value.substr(from, value.find_last_not_of(L" \t\r\n") - from + 1);
}

inline std::wstring canonical_category(std::wstring category) {
    constexpr auto previous = L"Вопросы для настоящих женщин";
    constexpr auto current = L"Вопросы для нежных дам";
    if (CompareStringOrdinal(category.c_str(), -1, previous, -1, TRUE) == CSTR_EQUAL ||
        CompareStringOrdinal(category.c_str(), -1, current, -1, TRUE) == CSTR_EQUAL)
        return current;
    return category;
}

inline bool valid(const Question& question) {
    auto field = [](const std::wstring& value, size_t limit) {
        return !value.empty() && value.size() <= limit &&
            value.find_first_of(L"\t\r\n") == std::wstring::npos &&
            value.find(L'\0') == std::wstring::npos;
    };
    return field(question.category, 60) && field(question.prompt, 240) &&
        question.correct >= 0 && question.correct < 4 &&
        std::all_of(question.choices.begin(), question.choices.end(), [&](const auto& choice) { return field(choice, 100); }) &&
        std::set<std::wstring>(question.choices.begin(), question.choices.end()).size() == 4;
}

inline std::wstring decode(const std::string& bytes) {
    if (bytes.empty()) return {};
    auto size = static_cast<int>(bytes.size());
    auto count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes.data(), size, nullptr, 0);
    if (!count) throw std::runtime_error("UTF-8");
    std::wstring result(count, L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes.data(), size, result.data(), count);
    return result;
}

inline std::string encode(const std::wstring& text) {
    if (text.empty()) return {};
    auto size = static_cast<int>(text.size());
    auto count = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), size, nullptr, 0, nullptr, nullptr);
    if (!count) throw std::runtime_error("UTF-8");
    std::string result(count, '\0');
    WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), size, result.data(), count, nullptr, nullptr);
    return result;
}

inline std::vector<Question> parse(const std::string& bytes) {
    auto text = decode(bytes);
    if (!text.empty() && text.front() == L'\ufeff') text.erase(0, 1);
    std::wistringstream stream(text);
    std::wstring line;
    std::vector<Question> result;
    for (unsigned number = 1; std::getline(stream, line); ++number) {
        if (!line.empty() && line.back() == L'\r') line.pop_back();
        if (trim(line).empty() || line == Header) continue;
        std::wistringstream columns(line);
        std::vector<std::wstring> values;
        std::wstring value;
        while (std::getline(columns, value, L'\t')) values.push_back(trim(value));
        if (line.back() == L'\t') values.emplace_back();
        if (values.size() == 7 && values[6].size() == 1 && values[6][0] >= L'1' && values[6][0] <= L'4') {
            Question question{canonical_category(values[0]), values[1], {values[2], values[3], values[4], values[5]}, values[6][0] - L'1'};
            if (valid(question)) {
                result.push_back(std::move(question));
                continue;
            }
        }
        throw std::runtime_error("TSV: " + std::to_string(number));
    }
    return result;
}

inline std::string read_file(const std::filesystem::path& path) {
    if (std::filesystem::file_size(path) > 2'000'000) throw std::runtime_error("TSV > 2 MB");
    std::ifstream file(path, std::ios::binary);
    if (!file) throw std::runtime_error("Open TSV");
    return {std::istreambuf_iterator<char>(file), {}};
}

inline std::vector<Question> built_in(HINSTANCE instance) {
    auto resource = FindResourceW(instance, MAKEINTRESOURCEW(101), RT_RCDATA);
    auto bytes = static_cast<const char*>(LockResource(LoadResource(instance, resource)));
    if (!bytes) throw std::runtime_error("Embedded question bank");
    return parse({bytes, SizeofResource(instance, resource)});
}

inline std::filesystem::path local_bank() {
    PWSTR directory = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &directory))) throw std::runtime_error("LocalAppData");
    const std::filesystem::path path(directory);
    CoTaskMemFree(directory);
    return path / L"Tupilka" / L"questions.tsv";
}

inline void save_bank(const std::filesystem::path& path, const std::vector<Question>& questions) {
    std::filesystem::create_directories(path.parent_path());
    auto temporary = path;
    temporary += L".tmp";
    {
        std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
        file << "\xef\xbb\xbf" << encode(Header) << '\n';
        for (const auto& q : questions) {
            file << encode(q.category) << '\t' << encode(q.prompt);
            for (const auto& choice : q.choices) file << '\t' << encode(choice);
            file << '\t' << q.correct + 1 << '\n';
        }
        file.close();
        if (!file) throw std::runtime_error("Save TSV");
    }
    if (!MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        throw std::runtime_error("Save TSV");
}

inline void shuffle_choices(Question& question, std::mt19937& random) {
    auto answer = question.choices[question.correct];
    std::shuffle(question.choices.begin(), question.choices.end(), random);
    question.correct = static_cast<int>(std::find(question.choices.begin(), question.choices.end(), answer) - question.choices.begin());
}
