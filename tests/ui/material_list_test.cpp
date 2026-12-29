// Lista de materiais e custos: fecha com o quantitativo, em Excel e em PDF. E as setas de apoio das lajes.
#include "core/actions/Walls.h"
#include "core/concrete/Reference.h"
#include "core/slabs/Ribs.h"
#include "core/export/Xlsx.h"
#include "core/materials/Presets.h"
#include "ui/MainWindow.h"
#include "ui/MaterialList.h"
#include "ui/PurchaseDialog.h"
#include "ui/SlabBearing.h"
#include "ui/SlabDialog.h"
#include "ui/FootingDialog.h"

#include <QAction>
#include <QPainter>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFile>
#include <QPushButton>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTest>
#include <gtest/gtest.h>

#include <cmath>
#include <cstdlib>
#include <cstring>
#include <map>
#include <numeric>

using namespace viga::ui;
namespace model = viga::model;
namespace concrete = viga::concrete;
using concrete::BillKind;
using concrete::BillPart;

namespace {
void shot(QWidget* widget, const char* name) {
    QApplication::processEvents();
    if (const char* folder = std::getenv("VIGA_SHOTS")) widget->grab().save(QString("%1/%2.png").arg(folder, name));
}

// Casa de dois pisos, 4 + 5 por 4 m, com lajes, paredes no piso de baixo e tudo detalhado.
struct House {
    MainWindow w{"inexistente"};
    int concrete_ = 0;
    House() {
        w.confirmDiscard = [] { return true; };
        doc().confirm = [](const QString&) { return true; };
        w.resize(1400, 900);
        w.show();
        EXPECT_TRUE(QTest::qWaitForWindowExposed(&w));
        model::StructuralModel m;
        for (const auto& preset : model::presetMaterials())
            if (preset.name.find("C25") != std::string::npos) {
                EXPECT_FALSE(m.putMaterial(preset));
            }
        concrete_ = m.materials().begin()->first;
        EXPECT_FALSE(m.putSection({0, "20x50", 0, 0, "cm2", "cm4", "rectangle", {0.2, 0.5}, "cm"}));
        EXPECT_FALSE(m.putSection({0, "20x40", 0, 0, "cm2", "cm4", "rectangle", {0.2, 0.4}, "cm"}));
        const auto node = [&](double x, double y, double z) {
            if (const auto found = m.nodeAtPoint({x, y, z})) return *found;
            int id = 0;
            EXPECT_FALSE(m.addNode3d({x, y, z}, false, &id));
            return id;
        };
        const auto bar = [&](int a, int b, int section) {
            int id = 0;
            EXPECT_FALSE(m.addElement(a, b, &id));
            EXPECT_FALSE(m.assign({id}, concrete_, section));
        };
        for (double z : {3.0, 6.0}) {
            for (double x : {0.0, 4.0, 9.0})
                for (double y : {0.0, 4.0}) bar(node(x, y, z - 3), node(x, y, z), 2);
            for (double y : {0.0, 4.0}) {
                bar(node(0, y, z), node(4, y, z), 1);
                bar(node(4, y, z), node(9, y, z), 1);
            }
            for (double x : {0.0, 4.0, 9.0}) bar(node(x, 0, z), node(x, 4, z), 1);
        }
        for (double x : {0.0, 4.0, 9.0})
            for (double y : {0.0, 4.0}) EXPECT_FALSE(m.setSupport(node(x, y, 0), model::kFixed3d));
        for (const auto& corners : viga::slabs::bays(m)) {
            model::Slab slab;
            slab.corners = corners, slab.material = concrete_, slab.thickness = 0.12;
            EXPECT_FALSE(m.putSlab(slab));
        }
        std::vector<int> low;
        for (const auto& [id, e] : m.elements())
            if (m.level(id) && m.point3d(e.start).z < 4) low.push_back(id);
        viga::actions::WallSettings wall{1900, 0, 0.2, "Bloco cerâmico, 14 cm"};
        EXPECT_TRUE(viga::actions::applyWalls(m, low, wall).errors.empty());
        doc().restore(m);
        EXPECT_TRUE(doc().analyze());
        EXPECT_TRUE(doc().detailAll().has_value());
    }
    Document& doc() { return *w.document(); }
    void prices() {
        auto p = doc().purchase();
        p.region.clear();
        for (const auto& i : materialBill(doc()).items) {
            if (i.diameter > 0) p.steel[concrete::steelKey(i.diameter, i.steel)] = 8;
            else p.materials[i.name] = i.kind == BillKind::Concrete ? 500 : i.kind == BillKind::Form ? 60 : 90;
        }
        EXPECT_TRUE(doc().setPurchase(p));
    }
};
double sum(const concrete::Bill& b, const std::function<bool(const concrete::BillItem&)>& want, double concrete::BillItem::* field) {
    double out = 0;
    for (const auto& i : b.items)
        if (want(i)) out += i.*field;
    return out;
}
// Um arquivo de dentro do .xlsx (guardado sem compressão).
std::string inside(const std::string& zip, const std::string& name) {
    for (std::size_t at = 0; at + 30 < zip.size();) {
        const auto read = [&](std::size_t offset, int bytes) {
            std::uint32_t v = 0;
            for (int i = 0; i < bytes; ++i) v |= static_cast<std::uint32_t>(static_cast<unsigned char>(zip[at + offset + i])) << (8 * i);
            return v;
        };
        if (read(0, 4) != 0x04034b50) break;
        const auto size = read(18, 4), label = read(26, 2);
        if (zip.compare(at + 30, label, name) == 0) return zip.substr(at + 30 + label, size);
        at += 30 + label + size;
    }
    return {};
}
}

TEST(MaterialListUi, TotalsMatchTheTakeoffAndEveryElementIsThere) {
    House h;
    const auto t = h.doc().takeoff();
    const auto b = materialBill(h.doc());
    const auto is = [](BillKind k) { return [k](const auto& i) { return i.kind == k; }; };
    const auto bars = [](const auto& i) { return i.diameter > 0; };
    EXPECT_NEAR(sum(b, is(BillKind::Concrete), &concrete::BillItem::quantity), t.volume, 1e-9);
    EXPECT_NEAR(sum(b, bars, &concrete::BillItem::net), t.steelMass, 1e-6);
    EXPECT_NEAR(sum(b, bars, &concrete::BillItem::length), t.steelLength, 1e-6);
    double bought = 0;
    int whole = 0;
    for (const auto& g : h.doc().cutting(t)) bought += g.boughtMass, whole += g.plan.bars;
    EXPECT_NEAR(sum(b, bars, &concrete::BillItem::quantity), bought, 1e-6);
    EXPECT_NEAR(sum(b, bars, &concrete::BillItem::bars), whole, 1e-6);
    // Fôrma e alvenaria à mão. Vigas de 20 × 50: 1,2 m²/m, 2 × (18 + 12) m.
    const auto of = [&](BillPart p, BillKind k) { return sum(b, [=](const auto& i) { return i.part == p && i.kind == k; }, &concrete::BillItem::quantity); };
    EXPECT_NEAR(of(BillPart::Beams, BillKind::Form), 1.2 * 2 * 30, 1e-9);
    EXPECT_NEAR(of(BillPart::Columns, BillKind::Form), 1.2 * 6 * 6, 1e-9);
    EXPECT_NEAR(of(BillPart::Slabs, BillKind::Form), 2 * 36, 1e-9);
    EXPECT_NEAR(of(BillPart::Walls, BillKind::Masonry), 30 * 2.5 * 0.8, 1e-9);
    EXPECT_EQ(b.unknownWalls, 0);
    // As barras por comprimento somam as peças da relação de aço.
    int pieces = 0, listed = 0;
    for (const auto& p : t.pieces) pieces += p.quantity;
    for (const auto& l : b.lengths) listed += l.quantity;
    EXPECT_EQ(listed, pieces);

    // Sem preços o total é zero, e a falta é dita; com preços, é a soma.
    auto none = h.doc().purchase();
    none.region.clear();
    ASSERT_TRUE(h.doc().setPurchase(none));
    EXPECT_EQ(materialBill(h.doc()).total, 0);
    EXPECT_GT(materialBill(h.doc()).unpriced, 3);
    h.prices();
    const auto full = materialBill(h.doc());
    EXPECT_EQ(full.unpriced, 0);
    EXPECT_NEAR(full.total, 500 * t.volume + 8 * bought + 60 * (1.2 * 60 + 1.2 * 36 + 72) + 90 * 60, 0.01);
}

TEST(MaterialListUi, ExcelAndPdfAreWrittenFromTheMenu) {
    House h;
    h.prices();
    QTemporaryDir folder;
    const QString xlsx = folder.filePath("lista.xlsx"), pdf = folder.filePath("lista.pdf");
    EXPECT_NE(h.w.findChild<QAction*>("actionMaterials"), nullptr);
    ASSERT_TRUE(h.w.exportMaterials(xlsx));
    ASSERT_TRUE(h.w.exportMaterials(pdf));
    QFile file(xlsx), paper(pdf);
    ASSERT_TRUE(file.open(QIODevice::ReadOnly) && paper.open(QIODevice::ReadOnly));
    EXPECT_TRUE(paper.readAll().startsWith("%PDF"));
    const std::string data = file.readAll().toStdString();
    const auto book = inside(data, "xl/workbook.xml"), brief = inside(data, "xl/worksheets/sheet1.xml"), detail = inside(data, "xl/worksheets/sheet2.xml");
    for (const char* name : {"\"Resumo\"", "\"Detalhe\"", "\"Aço\"", "\"Preços\""}) EXPECT_NE(book.find(name), std::string::npos) << name;
    // Começa pelo total; o detalhe vem recolhido e com fórmulas ligadas aos preços.
    EXPECT_LT(brief.find("CUSTO TOTAL (ESTRUTURA E ALVENARIA)"), brief.find("Por elemento"));
    EXPECT_LT(brief.find("Por elemento"), brief.find("Por material"));
    EXPECT_NE(detail.find("outlineLevel=\"3\" hidden=\"1\""), std::string::npos);
    EXPECT_NE(detail.find("<f>'Preços'!$C$"), std::string::npos);
    const QString html = materialsHtml(h.doc());
    for (const char* text : {"Custo total (estrutura e alvenaria)", "Lajes", "Vigas", "Pilares", "Alvenaria", "CA-50", "Alvenaria", "Aço por bitola e comprimento"})
        EXPECT_TRUE(html.contains(QString::fromUtf8(text))) << text;
    EXPECT_FALSE(html.contains("Faltam"));
    if (const char* out = std::getenv("VIGA_SHOTS")) {
        QFile::remove(QString("%1/lista.xlsx").arg(out)), QFile::copy(xlsx, QString("%1/lista.xlsx").arg(out));
        QFile::remove(QString("%1/lista.pdf").arg(out)), QFile::copy(pdf, QString("%1/lista.pdf").arg(out));
    }
    // Fôrma e alvenaria estão na janela de preços.
    PurchaseDialog dialog(&h.doc());
    QStringList names;
    auto* table = dialog.findChild<QTableWidget*>("purchaseMaterials");
    for (int r = 0; r < table->rowCount(); ++r) names << table->item(r, 0)->text();
    for (const char* kind : {"laje", "viga", "pilar", "fundação", "escada"}) EXPECT_TRUE(names.contains(QString("Fôrma de %1 — por m²").arg(kind))) << kind;
    EXPECT_TRUE(names.contains("Bloco cerâmico, 14 cm — por m²"));
}

TEST(MaterialListUi, WhatIsMissingIsSaid) {
    House h;
    auto m = h.doc().model();
    // Parede de um projeto antigo, sem o tipo, e as vigas sem detalhamento.
    model::Load old;
    old.type = model::LoadType::Distributed, old.value = -4750, old.origin = model::LoadOrigin::Wall;
    for (const auto& [id, d] : std::map(m.details())) m.removeDetail(id);
    ASSERT_FALSE(m.addLoadOnElement(old, 7, 0, 1));
    h.doc().restore(m);
    ASSERT_TRUE(h.doc().analyze());
    EXPECT_EQ(materialBill(h.doc()).unknownWalls, 1);
    const QString html = materialsHtml(h.doc());
    EXPECT_TRUE(html.contains("sem detalhamento"));
    EXPECT_TRUE(html.contains("antes da versão 0.40"));
    // "Bloco cerâmico, 14 cm" não está na tabela de alvenarias: não ganha preço de outra.
    EXPECT_TRUE(html.contains("Faltam 1 preço"));
}

TEST(ReferencePrices, EveryItemHasAPriceInBothStates) {
    model::StructuralModel m;
    for (const auto& preset : model::presetMaterials()) ASSERT_FALSE(m.putMaterial(preset));
    concrete::Purchase p;
    EXPECT_EQ(p.region, "SP");
    std::map<std::string, double> last;
    for (const char* region : {"SP", "RJ"}) {
        p.region = region;
        double before = 0;
        for (const auto& [id, material] : m.materials()) {
            const auto q = concrete::quoteFor(p, material.name, m);
            if (!model::looksConcrete(material)) continue;
            ASSERT_TRUE(q.price && q.work) << material.name;
            EXPECT_GT(*q.price, before);  // mais resistente, mais caro
            before = *q.price;
            EXPECT_FALSE(q.source.empty());
        }
        for (const char* name : concrete::kFormNames) EXPECT_TRUE(concrete::quoteFor(p, name, m).price) << name;
        for (std::size_t i = 0; i < viga::actions::masonryTable().size(); ++i) EXPECT_TRUE(concrete::quoteFor(p, concrete::masonryName(static_cast<int>(i)), m).price) << i;
        for (const auto& truss : viga::slabs::trusses()) EXPECT_TRUE(concrete::quoteFor(p, "Treliça " + truss.name, m).price) << truss.name;
        EXPECT_TRUE(concrete::quoteSteel(p, concrete::steelKey(0.005, 600)).work);
        double work = 1e9;
        for (double phi : {0.0063, 0.008, 0.010, 0.0125, 0.016}) {
            const auto q = concrete::quoteSteel(p, concrete::steelKey(phi, 500));
            ASSERT_TRUE(q.price && q.work) << phi;
            EXPECT_LT(*q.work, work);  // barra fina dá mais trabalho por quilo
            work = *q.work;
        }
        for (double phi : {0.020, 0.025, 0.032}) EXPECT_TRUE(concrete::quoteSteel(p, concrete::steelKey(phi, 500)).price);
    }
    // Alguns valores da tabela publicada, digitados de novo: C25, φ10 pronto, fôrma de viga e bloco de 14 cm.
    p.region = "SP";
    const auto material = [&](const char* text) {
        for (const auto& [id, x] : m.materials())
            if (x.name.find(text) != std::string::npos) return x.name;
        return std::string();
    };
    EXPECT_NEAR(*concrete::quoteFor(p, material("C25"), m).price, 543.76, 1e-9);
    const auto ten = concrete::quoteSteel(p, concrete::steelKey(0.010, 500));
    EXPECT_NEAR(*ten.price + *ten.work, 9.97, 1e-9);
    EXPECT_NEAR(*concrete::quoteFor(p, "Fôrma de viga", m).price, 143.52, 1e-9);
    EXPECT_NEAR(*concrete::quoteFor(p, "Bloco cerâmico vazado (vedação), 14 cm, revestimento 2 cm por face", m).price, 91.35, 1e-9);
    p.region = "RJ";
    EXPECT_NEAR(*concrete::quoteFor(p, material("C25"), m).price, 595.92, 1e-9);
    EXPECT_NEAR(*concrete::quoteFor(p, "Bloco cerâmico vazado (vedação), 14 cm", m).price, 97.04, 1e-9);
    // Aço de perfil não está na tabela; sem estado, nada está.
    EXPECT_FALSE(concrete::quoteFor(p, material("A36"), m).price);
    p.region.clear();
    EXPECT_FALSE(concrete::quoteFor(p, material("C25"), m).price);
    // O preço único de fôrma de um projeto antigo vale para todas.
    p.materials[concrete::kFormName] = 60;
    EXPECT_NEAR(*concrete::quoteFor(p, "Fôrma de pilar", m).price, 60, 1e-9);
}

TEST(ReferencePrices, TheBudgetIsReadyWithoutTypingAnything) {
    House h;
    auto m = h.doc().model();
    std::vector<int> low;
    for (const auto& [id, e] : m.elements())
        if (m.level(id) && m.point3d(e.start).z < 4) low.push_back(id);
    ASSERT_TRUE(viga::actions::applyWalls(m, low, {1900, 0, 0.2, concrete::masonryName(2) + ", revestimento 2 cm por face"}).errors.empty());
    h.doc().restore(m);
    ASSERT_TRUE(h.doc().analyze());
    const auto t = h.doc().takeoff();
    const auto b = materialBill(h.doc());
    EXPECT_EQ(b.unpriced, 0);
    // À mão: concreto com lançamento; fôrmas de 72, 72 e 43,2 m²; 60 m² de parede; aço comprado mais a montagem do que fica.
    double expected = t.volume * (543.76 + 56.79) + 72 * 49.02 + 72 * 143.52 + 43.2 * 80.24 + 60 * 91.35;
    const std::map<int, std::array<double, 2>> steel{{50, {6.33, 14.21}}, {63, {7.06, 12.72}}, {80, {7.10, 11.48}}, {100, {6.69, 9.97}}, {125, {5.80, 8.25}}, {160, {5.80, 7.86}}, {200, {6.69, 8.83}}};
    for (const auto& g : h.doc().cutting(t)) {
        const auto& [bar, placed] = steel.at(concrete::steelKey(g.diameter, g.grade).first);
        for (const auto& s : t.steel)
            if (concrete::steelKey(s.diameter, s.grade) == concrete::steelKey(g.diameter, g.grade)) expected += g.boughtMass * bar + s.mass * (placed - bar);
    }
    EXPECT_NEAR(b.total, expected, 0.01);
    const QString html = materialsHtml(h.doc()), top = budgetHtml(h.doc());
    EXPECT_TRUE(html.contains("SINAPI, novembro de 2026") && html.contains("São Paulo"));
    EXPECT_FALSE(html.contains("Faltam"));
    EXPECT_TRUE(top.contains("Pré-orçamento: R$") && top.contains("Alvenaria"));
    // O arquivo do projeto não ganha nada: a tabela é do programa.
    auto rio = h.doc().purchase();
    rio.region = "RJ";
    ASSERT_TRUE(h.doc().setPurchase(rio));
    EXPECT_GT(materialBill(h.doc()).total, b.total);
}

TEST(ReferencePrices, WallsWithoutTypeAreEstimatedFromTheLoad) {
    House h;
    auto m = h.doc().model();
    for (const auto& [id, load] : std::map(m.loads()))
        if (load.origin == model::LoadOrigin::Wall) m.remove({}, {}, {id});
    int beam = 0;
    for (const auto& [id, e] : m.elements())
        if (!beam && m.level(id)) beam = id;
    h.doc().restore(m);
    ASSERT_TRUE(h.doc().analyze());
    const auto area = [&] {
        double out = 0;
        for (const auto& i : materialBill(h.doc()).items) out += i.part == BillPart::Walls ? i.quantity : 0;
        return out;
    };
    // Sem parede, a linha da alvenaria continua lá, com a explicação.
    EXPECT_EQ(area(), 0);
    EXPECT_TRUE(materialsHtml(h.doc()).contains("Nenhuma parede foi lançada"));
    EXPECT_TRUE(budgetHtml(h.doc()).contains(">Alvenaria<"));
    // Parede antiga: 4,75 kN/m em 4 m, com 1,9 kN/m², dão 10 m².
    model::Load old;
    old.type = model::LoadType::Distributed, old.value = -4750, old.origin = model::LoadOrigin::Wall;
    ASSERT_FALSE(m.addLoadOnElement(old, beam, 0, m.length(beam)));
    const double wall = 4.75 * m.length(beam) / 1.9;
    // Carga digitada em triângulo, de 0 a 3,8 kN/m: média de 1,9, um m² por metro. A acidental não é parede.
    model::Load typed = old, live = old;
    typed.origin = live.origin = model::LoadOrigin::User, typed.value = 0, typed.valueEnd = -3800, live.action = model::Action::Live;
    ASSERT_FALSE(m.addLoadOnElement(typed, beam, 0, m.length(beam)));
    ASSERT_FALSE(m.addLoadOnElement(live, beam, 0, m.length(beam)));
    h.doc().restore(m);
    ASSERT_TRUE(h.doc().analyze());
    EXPECT_NEAR(area(), wall, 1e-9);
    const auto b = materialBill(h.doc());
    EXPECT_EQ(b.unknownWalls, 1);
    EXPECT_EQ(b.typedLoads, 1);
    EXPECT_NEAR(b.typedArea, m.length(beam), 1e-9);
    auto p = h.doc().purchase();
    p.typedWalls = true;
    ASSERT_TRUE(h.doc().setPurchase(p));
    EXPECT_NEAR(area(), wall + m.length(beam), 1e-9);
    EXPECT_TRUE(budgetHtml(h.doc()).contains("href='paredes'"));
    p.wallType = 3;  // 19 cm: 2,3 kN/m²
    ASSERT_TRUE(h.doc().setPurchase(p));
    EXPECT_NEAR(area(), (wall + m.length(beam)) * 1.9 / 2.3, 1e-9);
}

TEST(ReferencePrices, TheWindowComesFilledAndKeepsWhatIsTyped) {
    House h;
    const auto text = [](QTableWidget* t, int r, int c) { return t->item(r, c)->text(); };
    const auto close = [](PurchaseDialog& d) { d.findChild<QDialogButtonBox*>("purchaseButtons")->button(QDialogButtonBox::Ok)->click(); };
    const concrete::Purchase untouched = h.doc().purchase();
    {
        PurchaseDialog dialog(&h.doc());
        dialog.show();
        auto* materials = dialog.findChild<QTableWidget*>("purchaseMaterials");
        auto* steel = dialog.findChild<QTableWidget*>("purchaseSteel");
        EXPECT_EQ(text(materials, 0, 1), "543,76");
        EXPECT_EQ(text(materials, 0, 2), "56,79");
        for (int r = 0; r < steel->rowCount(); ++r)
            for (int c = 1; c < 4; ++c) EXPECT_FALSE(text(steel, r, c).isEmpty()) << r << c;
        // Todos os concretos e todas as alvenarias, usados ou não.
        QStringList named;
        for (int r = 0; r < materials->rowCount(); ++r)
            if (!text(materials, r, 1).isEmpty()) named << text(materials, r, 0);
        for (const char* fck : {"C20", "C25", "C30", "C35", "C40", "C45", "C50"}) EXPECT_EQ(named.filter(fck).size(), 1) << fck;
        EXPECT_GE(named.filter("Bloco").size(), static_cast<int>(viga::actions::masonryTable().size()));
        shot(&dialog, "precos_prontos");
        close(dialog);
    }
    EXPECT_TRUE(h.doc().purchase() == untouched);  // só abrir e aceitar não grava nada
    {
        PurchaseDialog dialog(&h.doc());
        auto* materials = dialog.findChild<QTableWidget*>("purchaseMaterials");
        auto* steel = dialog.findChild<QTableWidget*>("purchaseSteel");
        auto* region = dialog.findChild<QComboBox*>("purchaseRegion");
        materials->item(0, 1)->setText("510");
        steel->item(1, 3)->setText("4");
        region->setCurrentIndex(region->findData("RJ"));
        EXPECT_EQ(text(materials, 0, 1), "510,00");   // o digitado fica
        EXPECT_EQ(text(materials, 0, 2), "60,47");  // o resto muda de estado
        EXPECT_EQ(text(steel, 1, 1), "8,78");
        EXPECT_EQ(text(steel, 1, 3), "4,00");
        steel->item(1, 1)->setText("8,780");  // escrever o mesmo preço não é mudar
        materials->item(0, 2)->setText("");  // apagar volta à referência
        EXPECT_EQ(text(materials, 0, 2), "60,47");
        close(dialog);
    }
    const auto& p = h.doc().purchase();
    EXPECT_EQ(p.region, "RJ");
    EXPECT_EQ(p.materials.size(), 1u);
    EXPECT_NEAR(p.materials.begin()->second, 510, 1e-9);
    EXPECT_TRUE(p.work.empty() && p.steel.empty());
    EXPECT_EQ(p.steelWork.size(), 1u);
    EXPECT_TRUE(materialsHtml(h.doc()).contains("usam o preço informado no projeto"));
}

TEST(Xlsx, IsAWellFormedZipWithTheRightChecksums) {
    using namespace viga::xlsx;
    EXPECT_EQ(address(1, 1), "A1");
    EXPECT_EQ(address(12, 27), "AA12");
    Sheet s{"A & B", {10, 10}, {{{words("<x> & \"y\""), calc("1+1", 2, Format::Money)}}}, 0};
    const auto data = build({s}, "t");
    const auto sheet = inside(data, "xl/worksheets/sheet1.xml");
    EXPECT_NE(sheet.find("&lt;x&gt; &amp; &quot;y&quot;"), std::string::npos);
    EXPECT_NE(sheet.find("<f>1+1</f><v>2</v>"), std::string::npos);
    EXPECT_NE(inside(data, "xl/workbook.xml").find("A &amp; B"), std::string::npos);
    // CRC-32 conferido por outra conta, bit a bit.
    std::uint32_t crc = ~0u;
    for (const char c : sheet) {
        crc ^= static_cast<unsigned char>(c);
        for (int k = 0; k < 8; ++k) crc = crc & 1 ? (crc >> 1) ^ 0xEDB88320u : crc >> 1;
    }
    crc = ~crc;
    const auto at = data.find(sheet) - std::strlen("xl/worksheets/sheet1.xml") - 30;
    std::uint32_t stored = 0;
    for (int i = 0; i < 4; ++i) stored |= static_cast<std::uint32_t>(static_cast<unsigned char>(data[at + 14 + i])) << (8 * i);
    EXPECT_EQ(stored, crc);
}

TEST(SlabBearingUi, IsChosenInTheWindowAndShownWithArrows) {
    House h;
    const auto ids = h.doc().model().slabs();
    const auto steel = [&] {
        double out = 0;
        for (const auto& d : h.doc().slabDesigns()) out += d.steelMass;
        return out;
    };
    const double before = steel();
    SlabDialog dialog(&h.doc());
    dialog.show();
    dialog.select(1);
    auto* box = dialog.findChild<QComboBox*>("slabBearing");
    ASSERT_NE(box, nullptr);
    EXPECT_EQ(box->currentData().toInt(), 0);
    EXPECT_EQ(steel(), before);
    shot(&dialog, "slab_bearing_before");
    box->setCurrentIndex(box->findData(1));
    dialog.findChild<QPushButton*>("slabApply")->click();
    EXPECT_EQ(h.doc().model().slabs().at(1).way, 1);
    EXPECT_EQ(h.doc().model().slabs().at(2).way, 0);
    shot(&dialog, "slab_bearing_after");

    // Quatro setas ou duas: tinta azul nos sentidos certos.
    const auto blue = [](const std::array<bool, 4>& sides) {
        QImage image(200, 200, QImage::Format_RGB32);
        image.fill(Qt::white);
        QPainter p(&image);
        drawBearing(p, {0, 4, 0, 4, 0}, sides, [](double x, double y) { return QPointF(20 + 40 * x, 180 - 40 * y); }, {20, 14}, Qt::blue);
        p.end();
        std::array<int, 4> out{};
        for (int y = 0; y < 200; ++y)
            for (int x = 0; x < 200; ++x) {
                if (image.pixelColor(x, y).red() > 100) continue;
                const int dx = x - 100, dy = 100 - y;
                ++out[std::abs(dx) > std::abs(dy) ? (dx > 0 ? 1 : 3) : (dy > 0 ? 2 : 0)];
            }
        return out;
    };
    const auto four = blue({true, true, true, true}), two = blue({true, false, true, false});
    for (int n : four) EXPECT_GT(n, 30);
    EXPECT_GT(two[0], 30);
    EXPECT_GT(two[2], 30);
    EXPECT_EQ(two[1] + two[3], 0);
    h.w.findChild<QAction*>("actionView3d")->setChecked(true);
    shot(&h.w, "slab_bearing_3d");
}

TEST(SlabBearingUi, SlopedFootingIsACheckBox) {
    House h;
    FootingDialog dialog(&h.doc());
    dialog.show();
    auto* sloped = dialog.findChild<QCheckBox*>("footingSloped");
    ASSERT_NE(sloped, nullptr);
    EXPECT_FALSE(sloped->isChecked());
    dialog.findChild<QPushButton*>("footingCreate")->click();
    ASSERT_EQ(h.doc().model().footings().size(), 6u);
    double flat = 0, slope = 0;
    for (const auto& [id, d] : h.doc().footingDesigns()) flat += d.volume;
    sloped->setChecked(true);
    dialog.findChild<QTableWidget*>("footingTable")->selectAll();
    sloped->setChecked(true);  // a seleção carrega os dados da sapata marcada
    dialog.findChild<QPushButton*>("footingResize")->click();
    for (const auto& [id, f] : h.doc().model().footings()) EXPECT_TRUE(f.sloped);
    for (const auto& [id, d] : h.doc().footingDesigns()) {
        slope += d.volume;
        EXPECT_TRUE(d.ok()) << d.failures.front();
    }
    EXPECT_LT(slope, flat);
    shot(&dialog, "footing_sloped");
}
