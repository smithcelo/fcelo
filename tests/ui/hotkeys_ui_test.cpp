// A janela Hotkeys: todos os comandos em abas, com tecla em cima e sem tecla embaixo; trocar, criar, tirar, voltar e guardar.
#include "ui/Canvas3D.h"
#include "ui/Document.h"
#include "ui/HotkeyDialog.h"
#include "ui/Hotkeys.h"
#include "ui/MainWindow.h"
#include "ui/Session.h"
#include "ui/View3D.h"

#include <QAbstractButton>
#include <QAction>
#include <QFile>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPushButton>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTest>
#include <QToolButton>
#include <QTreeWidget>
#include <gtest/gtest.h>

#include <map>
#include <memory>
#include <set>

using namespace viga;
using ui::HotkeyDialog;
using ui::Hotkeys;
using ui::MainWindow;

namespace {
struct Window {
    std::unique_ptr<MainWindow> w = std::make_unique<MainWindow>("inexistente");
    HotkeyDialog* dialog = nullptr;
    explicit Window(const QString& session = {}) {
        w->resize(1366, 760);
        w->show();
        EXPECT_TRUE(QTest::qWaitForWindowExposed(w.get()));
        w->activateWindow();
        w->confirmDiscard = [] { return true; };
        w->document()->confirm = [](const QString&) { return true; };
        if (!session.isEmpty()) w->enableSession(session);
    }
    QAction* action(const char* name) { return w->findChild<QAction*>(name); }
    HotkeyDialog& open() {
        dialog = w->showHotkeys();
        QCoreApplication::processEvents();
        return *dialog;
    }
    template <class T> T* in(const char* name) { return dialog->findChild<T*>(name); }
    QTreeWidget* list() {
        auto* tabs = in<QTabWidget>("hotkeyTabs");
        return tabs->isVisible() ? qobject_cast<QTreeWidget*>(tabs->currentWidget()) : in<QTreeWidget>("hotkeysFound");
    }
    // Escolhe o comando na aba dele.
    void choose(const char* command) {
        auto* tabs = in<QTabWidget>("hotkeyTabs");
        for (int i = 0; i < tabs->count(); ++i)
            if (tabs->tabText(i).remove('&') == Hotkeys::groupOf(command)) tabs->setCurrentIndex(i);
        for (int i = 0; i < list()->topLevelItemCount(); ++i)
            if (auto* item = list()->topLevelItem(i); item->data(0, Qt::UserRole).toString() == command) return list()->setCurrentItem(item);
        ADD_FAILURE() << command;
    }
    void give(const char* command, const QKeySequence& key) {
        choose(command);
        in<QKeySequenceEdit>("hotkeyKey")->setKeySequence(key);
        in<QPushButton>("hotkeySave")->click();
    }
    QString status() { return in<QLabel>("hotkeyStatus")->text(); }
};
// Linhas de uma lista: nome do comando (vazio: tecla fixa), texto e tecla; os títulos ficam de fora.
struct Row {
    QString command, text, key;
};
std::vector<Row> rowsOf(const QTreeWidget* list, bool* mixed = nullptr) {
    std::vector<Row> out;
    bool empty = false;
    for (int i = 0; i < list->topLevelItemCount(); ++i) {
        const auto* item = list->topLevelItem(i);
        if (!(item->flags() & Qt::ItemIsSelectable)) continue;
        out.push_back({item->data(0, Qt::UserRole).toString(), item->text(0), item->text(1)});
        if (out.back().key.isEmpty()) empty = true;
        else if (empty && mixed) *mixed = true;
    }
    return out;
}
}

TEST(HotkeysUi, EveryCommandHasATabAndKeysComeFirst) {
    Window s;
    s.open();
    auto* tabs = s.in<QTabWidget>("hotkeyTabs");
    ASSERT_EQ(tabs->count(), Hotkeys::groups().size());
    std::multiset<QString> seen;
    for (int i = 0; i < tabs->count(); ++i) {
        bool mixed = false;
        const auto rows = rowsOf(qobject_cast<QTreeWidget*>(tabs->widget(i)), &mixed);
        EXPECT_FALSE(rows.empty()) << tabs->tabText(i).toStdString();
        EXPECT_FALSE(mixed) << tabs->tabText(i).toStdString() << ": um comando sem tecla apareceu antes de um com tecla";
        for (const auto& row : rows)
            if (!row.command.isEmpty()) seen.insert(row.command);
    }
    // Toda ação da janela está numa aba, e numa só. Comando novo sem grupo cai aqui.
    int commands = 0;
    for (const auto* a : s.w->actions()) {
        if (a->isSeparator()) continue;
        ++commands;
        EXPECT_FALSE(a->objectName().isEmpty()) << "comando sem nome: " << a->text().toStdString();
        EXPECT_EQ(seen.count(a->objectName()), 1u) << a->objectName().toStdString() << " (" << a->text().toStdString() << ") precisa de um grupo em Hotkeys.cpp";
    }
    EXPECT_EQ(seen.size(), static_cast<std::size_t>(commands));
    EXPECT_GT(commands, 120);
    for (const auto& name : Hotkeys::known()) EXPECT_EQ(seen.count(name), 1u) << name.toStdString() << " está na lista, mas não existe na janela";
    // Itens dos menus também são comandos da janela: nenhum fica fora.
    for (const auto* menu : s.w->findChildren<QMenu*>())
        for (const auto* a : menu->actions())
            if (!a->isSeparator() && !a->menu() && !a->objectName().isEmpty() && menu->objectName() != "recentMenu" && menu->objectName() != "exampleMenu") {
                EXPECT_TRUE(seen.count(a->objectName())) << a->objectName().toStdString();
            }
    // De fábrica, nenhuma tecla serve a dois, e nenhuma é das fixas.
    std::map<QString, QString> owner;
    for (const auto& c : s.w->hotkeys()->commands())
        for (const auto& key : c.usual) {
            const auto text = key.toString();
            EXPECT_TRUE(owner.emplace(text, c.action->objectName()).second) << text.toStdString();
            EXPECT_EQ(s.w->hotkeys()->refusal(key), "") << text.toStdString();
        }
}

TEST(HotkeysUi, AlphabeticalInsideEachBlock) {
    Window s;
    s.open();
    auto* tabs = s.in<QTabWidget>("hotkeyTabs");
    const auto flat = [](const QString& text) {
        QString out;
        for (const QChar c : text.normalized(QString::NormalizationForm_D))
            if (c.category() != QChar::Mark_NonSpacing) out += c.toLower();
        return out;
    };
    for (int i = 0; i < tabs->count(); ++i) {
        const auto rows = rowsOf(qobject_cast<QTreeWidget*>(tabs->widget(i)));
        for (std::size_t k = 0; k + 1 < rows.size(); ++k)
            if (rows[k].key.isEmpty() == rows[k + 1].key.isEmpty()) {
                EXPECT_LE(QString::localeAwareCompare(flat(rows[k].text), flat(rows[k + 1].text)), 0) << rows[k].text.toStdString() << " e " << rows[k + 1].text.toStdString();
            }
    }
}

TEST(HotkeysUi, GiveChangeTakeAndRestore) {
    Window s;
    s.open();
    int asked = 0;
    bool yes = true;
    s.dialog->confirm = [&](const QString&) { return ++asked, yes; };
    // Comando sem tecla ganha uma, sobe para o bloco de cima e passa a responder.
    auto* wind = s.action("actionWind");
    ASSERT_TRUE(wind->shortcuts().isEmpty());
    s.give("actionWind", QKeySequence("Ctrl+W"));
    EXPECT_EQ(wind->shortcut(), QKeySequence("Ctrl+W"));
    EXPECT_EQ(asked, 0);
    bool mixed = false;
    rowsOf(s.list(), &mixed);
    EXPECT_FALSE(mixed);
    EXPECT_EQ(s.list()->currentItem()->data(0, Qt::UserRole).toString(), "actionWind") << "a linha continua escolhida";
    EXPECT_TRUE(s.list()->currentItem()->text(1).contains("Ctrl+W"));
    // A tecla de outro: pergunta. Não: nada muda. Sim: passa, e o outro desce.
    yes = false;
    s.give("actionWalls", QKeySequence(Qt::Key_F6));
    EXPECT_EQ(asked, 1);
    EXPECT_TRUE(s.action("actionWalls")->shortcuts().isEmpty());
    EXPECT_EQ(s.action("actionDetailAll")->shortcut(), QKeySequence(Qt::Key_F6));
    yes = true;
    s.give("actionWalls", QKeySequence(Qt::Key_F6));
    EXPECT_EQ(s.action("actionWalls")->shortcut(), QKeySequence(Qt::Key_F6));
    EXPECT_TRUE(s.action("actionDetailAll")->shortcuts().isEmpty());
    EXPECT_FALSE(s.action("actionDetailAll")->iconText().contains("F6")) << "o botão não promete a tecla antiga";
    EXPECT_FALSE(s.action("actionDetailAll")->toolTip().contains("F6"));
    // Tecla escrita no botão acompanha a troca.
    s.give("actionAnalyze", QKeySequence("Ctrl+R"));
    EXPECT_TRUE(s.action("actionAnalyze")->iconText().contains("Ctrl+R")) << s.action("actionAnalyze")->iconText().toStdString();
    // Quem tem duas perde só a tomada.
    s.give("actionGroundBeams", QKeySequence("Ctrl+Y"));
    EXPECT_EQ(s.action("actionRedo")->shortcuts(), (QList<QKeySequence>{QKeySequence("Ctrl+Shift+Z")}));
    // Tirar.
    s.choose("actionWind");
    s.in<QPushButton>("hotkeyRemove")->click();
    EXPECT_TRUE(wind->shortcuts().isEmpty());
    // Voltar uma só: toma de volta a tecla que estava com outro.
    s.choose("actionDetailAll");
    s.in<QPushButton>("hotkeyUsual")->click();
    EXPECT_EQ(s.action("actionDetailAll")->shortcut(), QKeySequence(Qt::Key_F6));
    EXPECT_TRUE(s.action("actionWalls")->shortcuts().isEmpty());
    EXPECT_TRUE(s.action("actionDetailAll")->toolTip().contains("F6"));
    // Voltar todas.
    s.in<QPushButton>("hotkeyAll")->click();
    for (const auto& c : s.w->hotkeys()->commands()) EXPECT_EQ(c.action->shortcuts(), c.usual) << c.action->objectName().toStdString();
    EXPECT_FALSE(s.in<QPushButton>("hotkeyAll")->isEnabled());
}

TEST(HotkeysUi, FixedKeysAreRefused) {
    Window s;
    s.open();
    s.choose("actionWind");
    auto* key = s.in<QKeySequenceEdit>("hotkeyKey");
    ASSERT_TRUE(key->findChild<QLineEdit*>());
    EXPECT_EQ(key->findChild<QLineEdit*>()->placeholderText(), "Aperte a tecla");
    auto* save = s.in<QPushButton>("hotkeySave");
    for (const auto& bad : {QKeySequence(Qt::Key_X), QKeySequence(Qt::SHIFT | Qt::Key_Z), QKeySequence(Qt::Key_Escape), QKeySequence(Qt::Key_Return), QKeySequence(Qt::Key_0), QKeySequence(Qt::ALT | Qt::Key_A), QKeySequence(Qt::ALT | Qt::Key_F4), QKeySequence(Qt::META | Qt::Key_E)}) {
        key->setKeySequence(bad);
        EXPECT_FALSE(save->isEnabled()) << bad.toString().toStdString();
        EXPECT_FALSE(s.status().isEmpty()) << bad.toString().toStdString();
        EXPECT_FALSE(s.w->hotkeys()->refusal(bad).isEmpty());
        s.w->hotkeys()->assign(s.action("actionWind"), bad);
        EXPECT_TRUE(s.action("actionWind")->shortcuts().isEmpty());
    }
    key->setKeySequence(QKeySequence(Qt::CTRL | Qt::Key_X));
    EXPECT_TRUE(save->isEnabled()) << "com Ctrl, X está livre";
    // Duas combinações seguidas: vale a primeira.
    key->setKeySequence(QKeySequence("Ctrl+K, Ctrl+J"));
    EXPECT_EQ(key->keySequence(), QKeySequence("Ctrl+K"));
    // As fixas aparecem na aba Desenho, no bloco de cima, sem poder mudar.
    auto* tabs = s.in<QTabWidget>("hotkeyTabs");
    tabs->setCurrentIndex(static_cast<int>(Hotkeys::groups().indexOf("Desenho")));
    int fixed = 0;
    for (int i = 0; i < s.list()->topLevelItemCount(); ++i) {
        auto* item = s.list()->topLevelItem(i);
        if (!(item->flags() & Qt::ItemIsSelectable) || !item->data(0, Qt::UserRole).toString().isEmpty()) continue;
        ++fixed;
        s.list()->setCurrentItem(item);
        EXPECT_FALSE(key->isEnabled());
        EXPECT_FALSE(save->isEnabled());
    }
    std::set<QString> uses;
    for (const auto& f : s.w->hotkeys()->fixed()) uses.insert(f.text);
    EXPECT_EQ(fixed, static_cast<int>(uses.size()));
}

TEST(HotkeysUi, SearchLooksInEveryTab) {
    Window s;
    s.open();
    auto* search = s.in<QLineEdit>("hotkeySearch");
    search->setText("secao real");
    auto rows = rowsOf(s.list());
    EXPECT_GE(rows.size(), 7u) << "sem acento também acha";
    bool mixed = false;
    rowsOf(s.list(), &mixed);
    EXPECT_FALSE(mixed);
    search->setText("f5");
    rows = rowsOf(s.list());
    ASSERT_EQ(rows.size(), 1u);
    EXPECT_EQ(rows[0].command, "actionAnalyze");
    search->setText("isto não existe");
    EXPECT_TRUE(rowsOf(s.list()).empty());
    search->clear();
    EXPECT_TRUE(s.in<QTabWidget>("hotkeyTabs")->isVisible());
}

TEST(HotkeysUi, ChoicesStayOnTheComputer) {
    QTemporaryDir dir;
    {
        Window s(dir.path());
        s.open();
        s.dialog->confirm = [](const QString&) { return true; };
        s.give("actionWind", QKeySequence("Ctrl+W"));
        s.give("toolNode", QKeySequence(Qt::Key_E));   // toma a do Elemento
        s.give("toolElement", QKeySequence(Qt::Key_N));  // e as duas ficam trocadas
        s.choose("actionFit");
        s.in<QPushButton>("hotkeyRemove")->click();
        s.w->session()->settings().sync();
    }
    {
        Window s(dir.path());
        EXPECT_EQ(s.action("actionWind")->shortcut(), QKeySequence("Ctrl+W"));
        EXPECT_EQ(s.action("toolNode")->shortcut(), QKeySequence(Qt::Key_E));
        EXPECT_EQ(s.action("toolElement")->shortcut(), QKeySequence(Qt::Key_N));
        EXPECT_TRUE(s.action("actionFit")->shortcuts().isEmpty());
        EXPECT_EQ(s.action("actionAnalyze")->shortcut(), QKeySequence(Qt::Key_F5)) << "o resto não mudou";
        // Apertar a tecla nova faz o comando.
        s.w->view3d()->canvas()->setFocus();
        QTest::keyClick(s.w.get(), Qt::Key_E);
        EXPECT_TRUE(s.action("toolNode")->isChecked());
        s.w->hotkeys()->restoreAll();
        s.w->session()->settings().sync();
    }
    Window last(dir.path());
    EXPECT_EQ(last.action("toolNode")->shortcut(), QKeySequence(Qt::Key_N));
    EXPECT_EQ(last.action("actionFit")->shortcut(), QKeySequence(Qt::Key_F));
    // Arquivo estragado: a tecla inválida é ignorada e as outras valem.
    last.w->session()->settings().setValue("hotkeys/actionWind", "X");
    last.w->session()->settings().setValue("hotkeys/actionWalls", "Ctrl+W");
    last.w->hotkeys()->attach(&last.w->session()->settings());
    EXPECT_TRUE(last.action("actionWind")->shortcuts().isEmpty());
    EXPECT_EQ(last.action("actionWalls")->shortcut(), QKeySequence("Ctrl+W"));
}

// Os botões e caixas da tela também têm comando: o efeito é o do clique.
TEST(HotkeysUi, ButtonsOnScreenAreCommandsToo) {
    Window s;
    const std::pair<const char*, const char*> pairs[] = {{"view3dAxial", "view3dDiagramN"}, {"view3dBending", "view3dDiagramM"}, {"viewLoads", "view3dLoads"}, {"viewStressColors", "view3dStressColors"},
                                                         {"snapToggle", "snapButton"}, {"snapMiddle", "snap2"}, {"calcAlternate", "considerAlternate"}, {"loadSelfWeight", "selfWeight"}};
    for (const auto& [command, button] : pairs) {
        auto* box = s.w->findChild<QAbstractButton*>(button);
        ASSERT_TRUE(box) << button;
        ASSERT_TRUE(s.action(command)) << command;
        if (!box->isEnabled()) continue;
        const bool before = box->isChecked();
        s.action(command)->trigger();
        QCoreApplication::processEvents();
        EXPECT_NE(box->isChecked(), before) << command;
        s.action(command)->trigger();
        QCoreApplication::processEvents();
        EXPECT_EQ(box->isChecked(), before) << command;
    }
    // Vista 3D a partir do desenho no plano: troca a tela antes.
    s.w->setSpatialView(false);
    s.action("viewTop")->trigger();
    EXPECT_TRUE(s.w->spatialView());
    // Toda classificação aponta para um comando que existe.
    EXPECT_TRUE(s.action("calcSlabFlange"));
    EXPECT_EQ(Hotkeys::groupOf("calcSlabFlange"), "Cálculo");
    EXPECT_EQ(Hotkeys::groupOf("inventado"), "");
}
