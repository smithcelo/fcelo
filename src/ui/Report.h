#pragma once
#include "ui/Document.h"

#include <QImage>
#include <QString>
#include <functional>
#include <vector>

// Memorial de cálculo (PDF) e exportação dos resultados (CSV). Os dois usam os
// resultados do último cálculo: nada é recalculado nem alterado no projeto.
namespace viga::ui {
struct ReportFigure {
    QString title;
    QImage image;
};

// Estrutura com as cargas e diagramas, desenhados fora da tela.
std::vector<ReportFigure> reportFigures(Document& document);
// Memorial em HTML; a figura i é referida como "figura<i>", com a largura dada.
QString reportHtml(const Document& document, const std::vector<ReportFigure>& figures, int width);
// Um HTML com figuras em PDF A4; html recebe a largura útil. Devolve o motivo se não der.
QString writePdf(const QString& path, const QString& title, const std::vector<ReportFigure>& figures,
                 const std::function<QString(int width)>& html);
// Grava o PDF em A4. Devolve o motivo se não der.
QString writeReport(Document& document, const QString& path);
// Tabelas separadas por ';', com vírgula decimal (Excel em português).
QString resultsCsv(const Document& document);
QString writeCsv(const Document& document, const QString& path);
}
