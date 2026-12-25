#include "engine.h"
#include <QCoreApplication>
#include <QTemporaryDir>
#include <filesystem>
#include <iostream>

void editorChecks(const std::filesystem::path& scratch);
void readerChecks(const std::filesystem::path& scratch);

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    QTemporaryDir scratch(".build/check-XXXXXX");
    if (!scratch.isValid() || argc != 2)
        return 2;
    try {
        pdf::Library library;
        if (QString(argv[1]) == "editor")
            editorChecks(scratch.path().toStdString());
        else
            readerChecks(scratch.path().toStdString());
        if (pdf::rasterFlight.current() || pdf::textBytes.current())
            return 3;
        return 0;
    } catch (const pdf::Problem& error) {
        std::cerr << QString::fromStdWString(error.message).toStdString() << '\n';
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
    } catch (const pdf::PasswordNeeded&) {
        std::cerr << "Unexpected password prompt\n";
    }
    return 1;
}
