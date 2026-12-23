#pragma once
#include "core/drawing/Drawing.h"
#include "ui/Document.h"

#include <QString>

class QPainter;

namespace viga::ui {
std::vector<drawing::Sheet> sheetsOf(const Document& document);
// DXF ou PDF, conforme a extensão. Devolve o motivo se não der certo.
QString writeSheets(const Document& document, const QString& path, int* count = nullptr);
// Desenha a prancha num papel de "pixels" pontos por milímetro.
void paintSheet(QPainter& painter, const drawing::Sheet& sheet, double pixels);
}
