#include "window.h"
#include <QApplication>
#include <QCommandLineParser>
#include <QTextStream>
#include <QUrl>
#include <string_view>

int main(int argc, char** argv) {
    QCoreApplication::setOrganizationName("PDFViewer");
    QCoreApplication::setApplicationName("PDF Viewer");
    QCoreApplication::setApplicationVersion("1.0.0-preview.3");
    QCommandLineParser parser;
    parser.setApplicationDescription("Open, read and edit a local PDF.");
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addPositionalArgument("file", "A local PDF document.", "[file]");
    // Package checks and shell help do not need a running display server.
    if (argc == 2) {
        std::string_view option(argv[1]);
        if (option == "--version" || option == "-v" || option == "--help" || option == "-h" ||
            option == "--help-all") {
            QCoreApplication cli(argc, argv);
            parser.process(cli);
            return 0;
        }
    }
    QApplication app(argc, argv);
    QGuiApplication::setDesktopFileName("pdf-viewer");
    QApplication::setWindowIcon(QIcon(":/pdf-viewer.png"));
    parser.process(app);
    auto args = parser.positionalArguments();
    if (args.size() > 1) {
        QTextStream(stderr) << "Open one PDF per window.\n";
        return 2;
    }
    viewer::Window window;
    window.show();
    if (!args.isEmpty()) {
        QString file = args.front();
        if (file.startsWith("file://"))
            file = QUrl(file).toLocalFile();
        window.open(file);
    }
    return app.exec();
}
