#pragma once

#include <QList>
#include <QSet>
#include <QString>
#include <optional>

/// An ET-8550 set up with Epson's driver. name is the printer's name in CUPS, which lp is given; shown is
/// what the printer list shows. version is the driver's version, "" when the driver doesn't give it.
/// unlisted holds the settings the app sends that the driver doesn't list, as option=code, and is
/// nothing when the driver's lists couldn't be read.
struct FoundPrinter {
    QString name;
    QString shown;
    QString version;
    std::optional<QSet<QString>> unlisted;

    bool operator==(const FoundPrinter &) const = default;
};

/// What looking for printers found: the printers the app can print with, whether an ET-8550 was found
/// without Epson's driver, and the message that says why the printers couldn't be listed, if they couldn't.
struct PrinterSearch {
    QList<FoundPrinter> printers;
    bool withoutDriver = false;
    QString problem;

    bool operator==(const PrinterSearch &) const = default;
};

/// Finds the ET-8550 printers set up with Epson's driver, by what the driver says, never by name.
namespace Printers {

/// Waits for lpstat and lpoptions, so call it away from the window.
PrinterSearch find();

} // namespace Printers
