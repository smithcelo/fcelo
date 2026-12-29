#pragma once
#include "core/concrete/Bill.h"
#include "ui/Document.h"

#include <QString>
#include <string>

// Lista de materiais e custos: começa pelo total e vai abrindo, por elemento, material, classe e
// bitola. Em Excel, com fórmulas ligadas aos preços, ou em PDF.
namespace viga::ui {
concrete::Bill materialBill(const Document& document);
// De onde vêm os preços da lista.
QString priceBasis(const Document& document, const concrete::Bill& bill);
// O total e o custo de cada elemento, para o alto do Quantitativo.
QString budgetHtml(const Document& document);
std::string materialsXlsx(const Document& document);
QString materialsHtml(const Document& document);
// .pdf ou .xlsx, pela extensão. Devolve o motivo se não der.
QString writeMaterials(const Document& document, const QString& path);
}
