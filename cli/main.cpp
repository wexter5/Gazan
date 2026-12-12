#include "compiler/gazan.hpp"
#include "vm/native.hpp"

#include <algorithm>
#include <charconv>
#include <fstream>
#include <iostream>
#include <random>
#include <set>
#include <sstream>

#ifdef _WIN32
#include <windows.h>
#endif

namespace {
namespace fs = std::filesystem;

std::string utf8(const fs::path& path) {
    const auto value = path.u8string();
    return {value.begin(), value.end()};
}

bool isSource(const fs::path& path) {
    return path.extension() == ".gaz" || path.extension() == ".gazlib";
}

gazan::Class readSource(const fs::path& path) {
    if (!isSource(path)) throw std::runtime_error("Ожидался файл .gaz или .gazlib.");
    if (fs::file_size(path) > 1024 * 1024) throw std::runtime_error("Исходный файл превышает 1 МиБ.");
    std::ifstream input(path, std::ios::binary);
    if (!input) throw std::runtime_error("Не удалось прочитать исходник.");
    const std::string bytes{std::istreambuf_iterator<char>(input), {}};
    auto source = gazan::parse(gazan::lex(bytes));
    if (source.name.text != utf8(path.stem()))
        throw gazan::Diagnostic(source.name.position, "GZ1003: имя класса должно совпадать с именем файла.");
    return source;
}

bool isLibrary(const gazan::Class& source) {
    return !source.plugin && !source.handlers.empty() && source.classes.empty()
        && std::all_of(source.handlers.begin(), source.handlers.end(),
            [](const auto& handler) { return handler.kind == gazan::HandlerKind::callback; });
}

gazan::Module compile(const fs::path& path, bool& library) {
    auto source = readSource(path);
    library = isLibrary(source);
    if (path.extension() == ".gazlib" && !library)
        throw gazan::Diagnostic(source.name.position, "GZ1003: библиотека .gazlib должна содержать класс с методами.");
    if (library) {
        source.plugin = true;
        for (auto& handler : source.handlers) handler.name.text = source.name.text + "." + handler.name.text;
    }
    if (!source.classes.empty() && !source.plugin)
        throw gazan::Diagnostic(source.name.position, "GZ1003: подключение классов требует плагин.");
    std::set<std::string> loaded;
    for (const auto& [imported, gazlib] : source.classes) {
        if (!loaded.insert(imported.text).second || imported.text == source.name.text)
            throw gazan::Diagnostic(imported.position, "GZ1003: повторное подключение класса.");
        const auto filename = imported.text + (gazlib ? ".gazlib" : ".gaz");
        const auto dependency = path.parent_path() / fs::path(std::u8string(filename.begin(), filename.end()));
        try {
            auto cls = readSource(dependency);
            if (!isLibrary(cls))
                throw gazan::Diagnostic(cls.name.position, "GZ1003: подключаемый класс должен содержать методы.");
            for (auto& handler : cls.handlers) {
                handler.name.text = imported.text + "." + handler.name.text;
                source.handlers.push_back(std::move(handler));
            }
        } catch (const std::exception& error) {
            throw gazan::Diagnostic(imported.position, "GZ1003: не удалось подключить «" + utf8(dependency) + "». " + error.what());
        }
    }
    return gazan::compile(source);
}

void saveBinary(const fs::path& output, const std::string& bytes) {
    std::random_device random;
    auto staging = output;
    staging += ".tmp-" + std::to_string(random()) + "-" + std::to_string(random());
    if (!fs::create_directory(staging))
        throw std::runtime_error("Не удалось создать временный каталог для GAZC.");
    const auto pending = staging / "module";
    try {
        std::ofstream file(pending, std::ios::binary);
        file.write(bytes.data(), bytes.size());
        file.close();
        if (!file) throw std::runtime_error("Не удалось записать «" + utf8(output) + "».");
        fs::rename(pending, output);
    } catch (...) {
        std::error_code ignored;
        fs::remove(pending, ignored);
        fs::remove(staging, ignored);
        throw;
    }
    std::error_code ignored;
    fs::remove(staging, ignored);
}

void compileFile(const fs::path& path, bool save) {
    try {
        bool library = false;
        const auto module = compile(path, library);
        std::ostringstream encoded(std::ios::binary);
        gazan::write(encoded, module);
        const auto bytes = encoded.str();
        if (bytes.size() > 1024 * 1024) throw std::runtime_error("Файл GAZC превышает 1 МиБ.");
        if (!save || library) return;
        auto output = path;
        output.replace_extension(".gazc");
        saveBinary(output, bytes);
        std::cout << utf8(output) << '\n';
    } catch (const gazan::Diagnostic& error) {
        throw std::runtime_error(utf8(path) + ":" + std::to_string(error.position.line)
            + ":" + std::to_string(error.position.column) + ": " + error.what());
    }
}

int run(const std::vector<fs::path>& args) {
    if (args.size() == 1 && args[0] == "version") {
        std::cout << "Gazan 0.8.0 (GAZC 1–8)\n";
    } else if (args.size() >= 2 && (args[0] == "run" || (args[0] == "serve" && args.size() <= 3))) {
        std::ifstream input(args[1], std::ios::binary);
        if (!input) throw std::runtime_error("Не удалось открыть «" + utf8(args[1]) + "».");
        const auto module = gazan::read(input);
        if (args[0] == "serve") {
            unsigned port = 8080;
            if (args.size() == 3) {
                const auto text = utf8(args[2]);
                const auto parsed = std::from_chars(text.data(), text.data() + text.size(), port);
                if (parsed.ec != std::errc{} || parsed.ptr != text.data() + text.size() || port > 65535)
                    throw std::runtime_error("Порт должен быть от 0 до 65535.");
            }
            return gazan::serve(module, port, std::cout, std::cerr);
        }
        std::vector<std::string> arguments;
        std::transform(args.begin() + 2, args.end(), std::back_inserter(arguments), utf8);
        return gazan::runConsole(module, arguments, std::cin, std::cout);
    } else if (args.size() == 2 && args[0] == "inspect") {
        std::ifstream input(args[1], std::ios::binary);
        if (!input) throw std::runtime_error("Не удалось открыть «" + utf8(args[1]) + "».");
        gazan::inspect(std::cout, gazan::read(input));
    } else if (args.size() == 2 && args[0] == "compile") {
        compileFile(args[1], true);
    } else if (!args.empty() && args.size() <= 2 && (args[0] == "build" || args[0] == "check")) {
        const auto path = args.size() == 2 ? args[1] : fs::current_path();
        const bool save = args[0] == "build";
        if (!fs::is_directory(path)) {
            compileFile(path, save);
            return 0;
        }
        std::vector<fs::path> sources;
        for (const auto& entry : fs::directory_iterator(path))
            if (entry.is_regular_file() && isSource(entry.path())) sources.push_back(entry.path());
        if (sources.empty()) throw std::runtime_error("В каталоге нет файлов .gaz или .gazlib.");
        std::sort(sources.begin(), sources.end());
        for (const auto& source : sources) compileFile(source, save);
    } else {
        std::cerr << "Использование: gazan compile <файл.gaz> | build [путь] | check [путь]"
                     " | run <файл.gazc> [аргументы...] | serve <файл.gazc> [порт] | inspect <файл.gazc> | version\n";
        return 2;
    }
    return 0;
}

#ifdef _WIN32
using Argument = wchar_t;
#else
using Argument = char;
#endif

int start(int argc, Argument** argv) {
    try {
        std::vector<fs::path> args;
        for (int i = 1; i < argc; ++i) args.emplace_back(argv[i]);
        return run(args);
    } catch (const std::exception& error) {
        std::cerr << "Ошибка: " << error.what() << '\n';
        return 1;
    }
}
}

#ifdef _WIN32
int wmain(int argc, wchar_t** argv) {
    SetConsoleCP(CP_UTF8);
    SetConsoleOutputCP(CP_UTF8);
    return start(argc, argv);
}
#else
int main(int argc, char** argv) { return start(argc, argv); }
#endif
