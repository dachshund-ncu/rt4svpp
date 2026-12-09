
#include <QApplication>
#include <QIcon>
#include <QLocale>

#include <exception>
#include <iostream>
#include <string>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>

#include <memory>
#include <vector>
#endif

#include "body.h"
#include "interface/cli.h"
#include "interface/cli_runner.h"

#include <rt4sv_version.h>

int main(int argc, char* argv[])
{
#ifdef _WIN32
    // The console entry point receives narrow arguments in the active code page.
    // Read UTF-16 directly so paths survive regardless of the caller's locale.
    int argumentCount = 0;
    std::unique_ptr<wchar_t*, decltype(&LocalFree)> wideArguments(
        CommandLineToArgvW(GetCommandLineW(), &argumentCount), LocalFree);
    if (!wideArguments) {
        std::cerr << "Error: cannot read the Windows command line.\n";
        return 1;
    }
    std::vector<QByteArray> arguments;
    arguments.reserve(argumentCount);
    for (int index = 0; index < argumentCount; ++index)
        arguments.push_back(QString::fromWCharArray(wideArguments.get()[index]).toUtf8());
    std::vector<char*> utf8Arguments;
    utf8Arguments.reserve(arguments.size() + 1);
    for (auto& argument : arguments)
        utf8Arguments.push_back(argument.data());
    utf8Arguments.push_back(nullptr);
    argc = argumentCount;
    argv = utf8Arguments.data();
    if (GetFileType(GetStdHandle(STD_OUTPUT_HANDLE)) == FILE_TYPE_CHAR)
        SetConsoleOutputCP(CP_UTF8);
#endif

    const std::string programName =
        (argc > 0 && argv[0]) ? argv[0] : "rt4sv++";

    // Handle version before parsing.
    // Version support can later be moved into CliParser.
    for (int i = 1; i < argc; ++i) {
        if (argv[i] == nullptr)
            continue;

        const std::string arg(argv[i]);

        if (arg == "-v" || arg == "--version") {
            std::cout << "RT4SV++ version: "
                      << RT4SV_VERSION << '\n';
            return 0;
        }
    }

    CliOptions options;

    try {
        CliParser parser;
        options = parser.parse(argc, argv);
    }
    catch (const std::exception& e) {
        std::cerr << "Error: " << e.what() << '\n';
        return 1;
    }

    if (options.showHelp) {
        CliParser::printHelp(programName);
        return 0;
    }

    // Headless CLI mode
    if (options.hasOperations()) {
        QCoreApplication app(argc, argv);
        CliRunner runner;
        return runner.run(Session::fromArguments(options));
    }

    // Interactive GUI mode
    Q_INIT_RESOURCE(resources);

    // Desktop theme plugins can translate standard buttons using LANGUAGE.
    qputenv("LANGUAGE", "en");
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    QLocale::setDefault(QLocale(QLocale::English, QLocale::UnitedStates));

    rt4plot::configureGraphics();
    QApplication app(argc, argv);
    app.setApplicationVersion(QStringLiteral(RT4SV_VERSION));

    app.setWindowIcon(
        QIcon(":/images/deathstaradder.svg")
    );

    body window(nullptr, options);

    return app.exec();
}
