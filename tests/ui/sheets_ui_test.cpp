// Relação de aço de um prédio, preços, corte e pranchas de armação.
#include "core/concrete/Cutting.h"
#include "core/concrete/Formulas.h"
#include "core/drawing/Sheets.h"
#include "core/materials/Presets.h"
#include "ui/MainWindow.h"
#include "ui/PurchaseDialog.h"
#include "ui/Report.h"
#include "ui/SheetExport.h"

#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFile>
#include <QImage>
#include <QLineEdit>
#include <QPainter>
#include <QPushButton>
#include <QTabWidget>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTest>
#include <QTextBrowser>
#include <gtest/gtest.h>

#include <cmath>
#include <cstdlib>
#include <set>
#include <sstream>

using namespace viga;
using namespace viga::ui;
namespace rc = viga::concrete;

namespace {
struct Building {
    MainWindow w{"inexistente"};
    Building() {
        w.confirmDiscard = [] { return true; };
        doc().confirm = [](const QString&) { return true; };
        w.resize(1600, 900);
        w.show();
        EXPECT_TRUE(QTest::qWaitForWindowExposed(&w));
    }
    Document& doc() { return *w.document(); }
    void act(const char* name) {
        auto* found = w.findChild<QAction*>(name);
        ASSERT_NE(found, nullptr) << name;
        found->trigger();
        QApplication::processEvents();
    }
    // Vãos de 5 e 5 m em X (mais 5 m por vão extra) e 4 m em Y, dois pisos, tudo detalhado.
    void raise(int bays) {
        auto next = doc().model();
        int c25 = 0;
        for (const auto& item : model::presetMaterials())
            if (item.name.find("C25") != std::string::npos) ASSERT_FALSE(next.putMaterial(item, &c25));
        const int beam = sizing::sectionFor(next, {0.15, 0.50}), column = sizing::sectionFor(next, {0.20, 0.40});
        const auto node = [&](int i, int j, int k) {
            const model::Point3 p{5.0 * i, 4.0 * j, 3.0 * k};
            if (const auto found = next.nodeAtPoint(p)) return *found;
            int id = 0;
            EXPECT_FALSE(next.addNode3d(p, false, &id));
            return id;
        };
        const auto bar = [&](int a, int b, int section) {
            int id = 0;
            EXPECT_FALSE(next.addElement(a, b, &id));
            EXPECT_FALSE(next.assign({id}, c25, section));
        };
        for (int k = 0; k < 2; ++k)
            for (int j = 0; j < 2; ++j)
                for (int i = 0; i <= bays; ++i) {
                    const int low = node(i, j, k), high = node(i, j, k + 1);
                    bar(low, high, column);
                    if (k == 0) EXPECT_FALSE(next.setSupport(low, model::kFixed3d));
                }
        for (int k = 1; k <= 2; ++k) {
            for (int j = 0; j < 2; ++j)
                for (int i = 0; i < bays; ++i) {
                    const int a = node(i, j, k), b = node(i + 1, j, k);
                    bar(a, b, beam);
                }
            for (int i = 0; i <= bays; ++i) {
                const int a = node(i, 0, k), b = node(i, 1, k);
                bar(a, b, beam);
            }
        }
        doc().restore(next);
        model::Slab slab;
        slab.material = c25, slab.thickness = 0.10, slab.live = 2e3;
        doc().setSlabEdgeSteel(false);  // só as barras que passam de uma laje à outra
        ASSERT_TRUE(doc().createSlabs(slab));
        ASSERT_TRUE(doc().analyze());
        for (const bool columns : {false, true}) {
            std::vector<std::pair<rc::BeamDetail, sizing::Shape>> all;
            for (const auto& member : sizing::members(doc().model(), columns, {})) all.emplace_back(member.detail, member.current);
            ASSERT_TRUE(doc().applySections(all, true));
        }
        model::Footing footing;
        footing.material = c25, footing.soil = 200e3;
        ASSERT_EQ(doc().createFootings(footing), 2 * (bays + 1));
        for (const auto& [id, d] : doc().designs()) ASSERT_TRUE(d.ok()) << d.failures.front();
        for (const auto& [id, d] : doc().columnDesigns()) ASSERT_TRUE(d.ok()) << d.failures.front();
        for (const auto& d : doc().slabDesigns()) ASSERT_TRUE(d.ok());
        for (const auto& [id, d] : doc().footingDesigns()) ASSERT_TRUE(d.ok());
    }
};

std::set<std::string> textsOf(const std::vector<drawing::Sheet>& sheets) {
    std::set<std::string> out;
    for (const auto& sheet : sheets)
        for (const auto& text : sheet.drawing.texts) out.insert(text.text);
    return out;
}
}

TEST(Schedule, AddsUpToTheSteelOfEveryPiece) {
    Building b;
    b.raise(2);
    const auto t = b.doc().takeoff();
    double expected = 0, sum = 0;
    for (const auto& [id, d] : b.doc().designs()) expected += d.steelMass + d.stirrupMass;
    for (const auto& [id, d] : b.doc().columnDesigns()) expected += d.steelMass + d.stirrupMass;
    for (const auto& d : b.doc().slabDesigns()) expected += d.steelMass;
    for (const auto& [id, d] : b.doc().footingDesigns()) expected += d.steelMass + d.starterMass;
    int joined = 0;
    for (const auto& p : t.pieces) {
        sum += p.mass();
        EXPECT_GT(p.number, 0);
        // A forma explica o comprimento de corte.
        const double shape = p.use == rc::BarUse::Stirrup ? 2 * (p.side0 + p.side1) : p.straight;
        EXPECT_NEAR(shape + p.hook0 + p.hook1, p.length, 1e-9) << p.place << " N" << p.number;
        if (p.use == rc::BarUse::SlabTop) {
            // Sobre a viga do meio as duas metades são uma barra só, com um gancho em cada ponta.
            EXPECT_GT(p.other, p.id);
            EXPECT_GT(p.hook0, 0);
            EXPECT_GT(p.hook1, 0);
            ++joined;
        }
    }
    EXPECT_EQ(joined, 2);  // uma por piso
    EXPECT_NEAR(sum, expected, 1e-6 * expected);
    EXPECT_NEAR(t.steelMass, expected, 1e-6 * expected);
    // O plano de corte cobre tudo e compra um pouco mais.
    double net = 0, bought = 0;
    for (const auto& g : b.doc().cutting(t)) {
        net += g.netMass, bought += g.boughtMass;
        EXPECT_LE(g.plan.bars, g.plan.bound + 1);
    }
    EXPECT_NEAR(net, expected, 1e-6 * expected);
    EXPECT_GT(bought, net);
    EXPECT_LT(bought, 1.2 * net);
}

TEST(SheetsUi, PricesAndCutsShowInTheTabs) {
    Building b;
    b.raise(2);
    auto* tabs = b.w.findChild<QTabWidget*>("bottomTabs");
    auto* takeoff = b.w.findChild<QTextBrowser*>("takeoff");
    auto* cuts = b.w.findChild<QTextBrowser*>("cutting");
    tabs->setCurrentWidget(takeoff);
    // Sem ninguém preencher nada: pré-orçamento com os preços de referência.
    EXPECT_TRUE(takeoff->toPlainText().contains(QString::fromUtf8("Pré-orçamento: R$")));
    EXPECT_FALSE(takeoff->toPlainText().contains("informar"));
    EXPECT_TRUE(takeoff->toPlainText().contains("CA-60"));
    // O atalho do preço abre a janela.
    emit takeoff->anchorClicked(QUrl("precos"));
    QApplication::processEvents();
    auto* dialog = b.w.findChild<PurchaseDialog*>();
    ASSERT_NE(dialog, nullptr);
    auto* materials = dialog->findChild<QTableWidget*>("purchaseMaterials");
    auto* steel = dialog->findChild<QTableWidget*>("purchaseSteel");
    ASSERT_TRUE(materials->item(0, 0)->text().contains("C25"));  // o que está em uso vem primeiro
    // Sem a tabela, só valem os preços digitados.
    EXPECT_EQ(materials->item(0, 1)->text(), "543,76");
    auto* region = dialog->findChild<QComboBox*>("purchaseRegion");
    region->setCurrentIndex(region->findData(QString()));
    for (int r = 0; r < steel->rowCount(); ++r) EXPECT_TRUE(steel->item(r, 1)->text().isEmpty() && steel->item(r, 2)->text().isEmpty() && steel->item(r, 3)->text().isEmpty());
    materials->item(0, 1)->setText("500");
    // Preço por barra vira preço por quilo: φ5 tem 0,154 kg/m, 1,85 kg por barra.
    ASSERT_TRUE(steel->item(0, 0)->text().contains("CA-60"));
    steel->item(0, 2)->setText("18,50");
    const double perKilo = 18.5 / (12 * rc::barMass(0.005));
    EXPECT_NEAR(steel->item(0, 1)->text().replace(',', '.').toDouble(), perKilo, 1e-3);
    // Trocar a barra comercial muda o preço da barra, não o do quilo.
    dialog->findChild<QPushButton*>("purchaseRepeat")->click();
    for (int r = 0; r < steel->rowCount(); ++r) EXPECT_FALSE(steel->item(r, 1)->text().isEmpty());
    if (const char* folder = std::getenv("VIGA_SHOTS")) dialog->grab().save(QString("%1/precos.png").arg(folder));
    // Texto que não é número não passa.
    steel->item(1, 1)->setText("caro");
    dialog->findChild<QDialogButtonBox*>("purchaseButtons")->button(QDialogButtonBox::Ok)->click();
    EXPECT_TRUE(b.doc().purchase().steel.empty());
    steel->item(1, 1)->setText("10");
    dialog->findChild<QDialogButtonBox*>("purchaseButtons")->button(QDialogButtonBox::Ok)->click();
    QApplication::processEvents();
    EXPECT_TRUE(b.doc().isModified());
    EXPECT_TRUE(b.doc().solved());  // preço não descarta resultados
    // Custo conferido à mão: concreto por volume, aço pelas barras inteiras.
    const auto t = b.doc().takeoff();
    double cost = 500 * t.volume;
    for (const auto& g : b.doc().cutting(t))
        cost += g.boughtMass * b.doc().purchase().steel.at(rc::steelKey(g.diameter, g.grade));
    QString shown = QString::number(cost, 'f', 2).replace('.', ',');
    shown.insert(shown.size() - 6, '.');
    EXPECT_TRUE(takeoff->toPlainText().contains("R$ " + shown)) << shown.toStdString();
    if (const char* folder = std::getenv("VIGA_SHOTS")) b.w.grab().save(QString("%1/quantitativo-precos.png").arg(folder));

    tabs->setCurrentWidget(cuts);
    const QString text = cuts->toPlainText();
    for (const char* piece : {"O que comprar", "Estribos e ganchos", "Como cortar", "V1, V2 N1", "mínimo possível"})
        EXPECT_TRUE(text.contains(QString::fromUtf8(piece))) << piece;
    if (const char* folder = std::getenv("VIGA_SHOTS")) {
        QTextBrowser page;
        page.resize(1100, 1300);
        page.setHtml(cuts->toHtml());
        page.grab().save(QString("%1/corte.png").arg(folder));
    }
    // Planilha e memorial trazem o mesmo.
    const QString csv = resultsCsv(b.doc());
    EXPECT_TRUE(csv.contains("LISTA DE CORTE"));
    EXPECT_TRUE(csv.contains("COMO CORTAR AS BARRAS"));
    const QString report = reportHtml(b.doc(), {}, 700);
    EXPECT_TRUE(report.contains(QString::fromUtf8("Corte do aço")));
    EXPECT_FALSE(report.contains("href='precos'"));
    // Barra de 6 m: mais barras e um plano novo.
    auto shorter = b.doc().purchase();
    const int before = b.doc().cutting(t).back().plan.bars;
    shorter.stock = 6;
    ASSERT_TRUE(b.doc().setPurchase(shorter));
    EXPECT_GT(b.doc().cutting(t).back().plan.bars, before);
}

TEST(SheetsUi, EveryPositionIsDrawnAndListed) {
    Building b;
    b.raise(3);  // vigas de 15 m: barras maiores que as de 12 m
    const auto sheets = sheetsOf(b.doc());
    ASSERT_GE(sheets.size(), 4u);
    const auto texts = textsOf(sheets);
    const auto has = [&](const std::string& piece) {
        return std::any_of(texts.begin(), texts.end(), [&](const std::string& text) { return text.find(piece) != std::string::npos; });
    };
    for (const char* title : {"ARMAÇÃO DAS VIGAS", "ARMAÇÃO DOS PILARES", "ARMAÇÃO DAS LAJES", "ARMAÇÃO DAS SAPATAS",
                              "RELAÇÃO DO AÇO", "RESUMO DO AÇO", "ARMADURA INFERIOR", "ARMADURA SUPERIOR", "CORTE A-A"})
        EXPECT_TRUE(has(title)) << title;
    EXPECT_TRUE(has("emendar, traspasse"));
    EXPECT_TRUE(has("Folha 1/" + std::to_string(sheets.size())));
    const auto t = b.doc().takeoff();
    double mass = 0;
    for (const auto& p : t.pieces) {
        // "N3 2 φ8 ... C=418" aparece no desenho da peça ou de uma igual a ela.
        std::string phi = std::to_string(std::lround(p.diameter * 1e4) / 10);
        if (const long tenth = std::lround(p.diameter * 1e4) % 10) phi += "," + std::to_string(tenth);
        const std::string start = "N" + std::to_string(p.number) + " " + std::to_string(p.quantity) + " φ" + phi;
        const std::string end = "C=" + std::to_string(static_cast<int>(std::ceil(p.length * 100 - 1e-6)));
        EXPECT_TRUE(std::any_of(texts.begin(), texts.end(), [&](const std::string& text) {
            return text.find(start) != std::string::npos && text.find(end) != std::string::npos;
        })) << p.place << ": " << start << " " << end;
        mass += p.mass();
    }
    // Os resumos somam o aço todo (arredondado a 0,1 kg por folha de resumo).
    double listed = 0;
    int summaries = 0;
    for (const auto& sheet : sheets)
        for (std::size_t i = 0; i < sheet.drawing.texts.size(); ++i)
            if (sheet.drawing.texts[i].text == "Total") {
                std::string value = sheet.drawing.texts[i + 3].text;
                std::replace(value.begin(), value.end(), ',', '.');
                listed += std::stod(value), ++summaries;
            }
    EXPECT_EQ(summaries, 4);
    EXPECT_NEAR(listed, mass, 0.05 * summaries + 1e-6);
    // Nada sai da folha.
    for (const auto& sheet : sheets) {
        const auto box = sheet.drawing.bounds();
        EXPECT_GE(box.x0, -1e-6) << sheet.title;
        EXPECT_GE(box.y0, -1e-6) << sheet.title;
        EXPECT_LE(box.x1, sheet.width + 1e-6) << sheet.title;
        EXPECT_LE(box.y1, sheet.height + 1e-6) << sheet.title;
    }
}

TEST(SheetsUi, DxfIsWellFormedAndPdfIsWritten) {
    Building b;
    b.raise(2);
    QTemporaryDir folder;
    const QString dxf = folder.filePath("prédio - armação.dxf"), pdf = folder.filePath("p.pdf");
    ASSERT_TRUE(b.w.exportSheets(dxf));
    ASSERT_TRUE(b.w.exportSheets(pdf));
    QFile file(dxf);
    ASSERT_TRUE(file.open(QIODevice::ReadOnly));
    const QByteArray bytes = file.readAll();
    auto lines = bytes.split('\n');
    ASSERT_TRUE(lines.back().isEmpty());
    lines.removeLast();
    ASSERT_EQ(lines.size() % 2, 0);
    // Pares código/valor, seções que abrem e fecham, camadas declaradas.
    std::set<QByteArray> layers, used;
    int depth = 0, sections = 0, texts = 0, open = 0;
    QByteArray entity, table;
    for (qsizetype i = 0; i < lines.size(); i += 2) {
        bool ok = false;
        const int code = lines[i].trimmed().toInt(&ok);
        ASSERT_TRUE(ok) << "linha " << i + 1;
        const QByteArray value = lines[i + 1].chopped(1);  // sem o \r
        ASSERT_TRUE(lines[i + 1].endsWith('\r'));
        if (code == 0) {
            entity = value;
            if (value == "SECTION") ++depth, ++sections;
            if (value == "ENDSEC") --depth;
            if (value == "POLYLINE") ++open;
            if (value == "SEQEND") --open;
            if (value == "TEXT") ++texts;
            EXPECT_GE(depth, 0);
        } else if (code == 2 && entity == "LAYER") {
            layers.insert(value);
        } else if (code == 8) {
            used.insert(value);
        } else if (code >= 10 && code < 60) {
            value.toDouble(&ok);
            EXPECT_TRUE(ok) << value.constData();
        }
    }
    EXPECT_EQ(depth, 0);
    EXPECT_EQ(open, 0);
    EXPECT_EQ(sections, 4);
    EXPECT_GT(texts, 200);
    EXPECT_EQ(lines[lines.size() - 1].trimmed(), "EOF");
    for (const auto& layer : used) EXPECT_TRUE(layers.count(layer)) << layer.constData();
    EXPECT_TRUE(bytes.contains("%%c"));                  // o φ vira o símbolo de diâmetro
    EXPECT_TRUE(bytes.contains("ARMA\xC7\xC3O DAS VIGAS"));  // acentos na página 1252
    EXPECT_FALSE(bytes.contains("\xCF\x86"));
    QFile page(pdf);
    ASSERT_TRUE(page.open(QIODevice::ReadOnly));
    EXPECT_TRUE(page.read(5) == "%PDF-");
    EXPECT_GT(page.size(), 10000);
    if (const char* shots = std::getenv("VIGA_SHOTS")) {
        const auto sheets = sheetsOf(b.doc());
        QImage image(static_cast<int>(sheets[0].width / 5 * 3), static_cast<int>(sheets[0].height / 5 * 3), QImage::Format_RGB32);
        image.fill(Qt::white);
        QPainter p(&image);
        p.setRenderHint(QPainter::Antialiasing);
        paintSheet(p, sheets[0], 3);
        p.end();
        image.save(QString("%1/prancha-vigas.png").arg(shots));
        QFile::copy(dxf, QString("%1/prancha.dxf").arg(shots));
    }
}

TEST(SheetsUi, WhatDoesNotPassStaysOutAndIsNamed) {
    Building b;
    QStringList messages;
    QObject::connect(&b.doc(), &Document::message, [&](const QString& text) { messages << text; });
    b.raise(2);
    auto next = b.doc().model();
    for (const auto& [id, detail] : b.doc().model().details()) {
        if (detail.column) continue;
        auto weak = detail;
        weak.params.phiBottom = 0.032;  // não cabe na largura de 15 cm
        weak.params.phiStirrup = 0.0125;
        ASSERT_FALSE(next.setDetail(weak));
        break;
    }
    b.doc().restore(next);
    ASSERT_TRUE(b.doc().analyze());
    const auto t = b.doc().takeoff();
    ASSERT_EQ(t.failing.size(), 1u);
    messages.clear();
    QTemporaryDir folder;
    ASSERT_TRUE(b.w.exportSheets(folder.filePath("x")));
    EXPECT_TRUE(QFile::exists(folder.filePath("x.dxf")));
    const QString name = QString::fromStdString(b.doc().model().elementNames(b.doc().model().details().at(t.failing[0]).elements));
    ASSERT_FALSE(messages.isEmpty());
    EXPECT_TRUE(messages.back().contains(QString::fromUtf8("FORA das pranchas")));
    EXPECT_TRUE(messages.back().contains(name));
}
