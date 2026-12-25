#pragma once
#include "engine.h"
#include <QPrinter>

namespace viewer {
// All page numbers exposed through the print dialog are one-based.
int printDocument(pdf::Document& doc, QPrinter& printer, int current, bool replace, bool actualSize,
                  const pdf::Cancel& stop = {}, const pdf::Progress& progress = {});
} // namespace viewer
