#include "ui/Hotkeys.h"

#include <QAbstractButton>
#include <QAction>
#include <QCoreApplication>
#include <QRegularExpression>
#include <QSettings>
#include <QWidget>

#include <algorithm>

namespace viga::ui {
namespace {
QString tr(const char* text) { return QCoreApplication::translate("viga::ui::Hotkeys", text); }

// Todo comando novo entra aqui; um teste falha se algum ficar de fora.
struct Group {
    const char* name;
    std::initializer_list<const char*> commands;
};
const Group kGroups[] = {
    {QT_TRANSLATE_NOOP("viga::ui::Hotkeys", "Arquivo"), {"actionNew", "actionOpen", "actionImportRobot", "actionUnderlay", "actionSave", "actionSaveAs", "actionQuit"}},
    {QT_TRANSLATE_NOOP("viga::ui::Hotkeys", "Desenho"),
     {"toolSelect", "toolNode", "toolElement", "toolSlab", "toolSupport", "toolHinge", "actionRotateSupport", "actionRoof", "actionColumnLines", "actionFloorType", "actionStairs", "actionWorks", "actionLibraryMaterials", "actionSections",
      "snapToggle", "snapAllOn", "snapAllOff", "snapNode", "snapMiddle", "snapCross", "snapCentre", "snapSquare", "snapAligned", "snapAlong", "snapPlan", "snapGridToggle"}},
    {QT_TRANSLATE_NOOP("viga::ui::Hotkeys", "Edição"),
     {"actionUndo", "actionRedo", "actionDelete", "actionCopy", "actionPaste", "actionMirror", "actionTurn", "actionSelectAll", "actionSelectBeams", "actionSelectColumns", "actionSearch", "actionGroups"}},
    {QT_TRANSLATE_NOOP("viga::ui::Hotkeys", "Vistas"),
     {"actionZoomIn", "actionZoomOut", "actionFit", "actionView3d", "viewIso", "viewTop", "viewFront", "viewSide", "actionSkeleton", "actionSolids", "actionProperties", "actionMessages", "actionResetLayout", "actionShowBeams", "actionShowColumns", "actionShowSlabs",
      "actionShowFootings", "actionShowStairs", "actionShowWorks", "actionShowAllGroups", "viewLoads", "viewStressColors", "viewSolidBeams", "viewSolidColumns", "viewSolidSlabs", "viewSolidFootings", "viewSolidStairs", "viewSolidWorks"}},
    {QT_TRANSLATE_NOOP("viga::ui::Hotkeys", "Cargas"), {"toolForce", "toolMoment", "toolDistributed", "actionWalls", "actionWind", "actionCombinations", "loadSelfWeight"}},
    {QT_TRANSLATE_NOOP("viga::ui::Hotkeys", "Cálculo"),
     {"actionAnalyze", "actionConsiderations", "actionVibration", "analysisLinear", "analysisPDelta", "analysisLarge", "analysisBuckling", "actionAnalysisOptions", "actionTorsionStiffness", "actionReduceTorsion", "actionJoints",
      "actionDiaphragm", "actionSlabMesh", "actionColumnWidth", "calcCombinations", "calcAlternate", "calcSoil", "calcShared", "calcStrain", "calcSlabFrames", "calcEdgeSteel", "calcSlabFlange", "calcCracked"}},
    {QT_TRANSLATE_NOOP("viga::ui::Hotkeys", "Resultados"),
     {"plotStructure", "plotShear", "plotMoment", "plotAxial", "plotDeformed", "plotRotation", "plotBuckling", "actionReactions", "actionValues", "actionAlerts", "actionResultsTable", "view3dAxial", "view3dShear", "view3dTorsion",
      "view3dBending", "viewDeformed"}},
    {QT_TRANSLATE_NOOP("viga::ui::Hotkeys", "Dimensionamento"),
     {"actionDetail", "actionDetailAll", "actionSlabs", "actionFootings", "actionLowerSupports", "actionGroundBeams", "actionSteel", "actionJointsSteel", "actionRedoJoints", "actionSizing", "actionStudy", "actionPending", "actionChanges", "plotDetailing"}},
    {QT_TRANSLATE_NOOP("viga::ui::Hotkeys", "Entrega"), {"actionReport", "actionSheets", "actionMaterials", "actionCsv", "actionPurchase"}},
    {QT_TRANSLATE_NOOP("viga::ui::Hotkeys", "Ajuda"), {"actionHotkeys", "actionAudit", "actionAbout"}},
};
QString native(const QKeySequence& key) { return key == QKeySequence(Qt::Key_Return) ? QString("Enter") : key.toString(QKeySequence::NativeText); }
}

Hotkeys::Hotkeys(QWidget* owner) : QObject(owner) {
    for (auto* a : owner->actions()) {
        if (a->isSeparator() || a->objectName().isEmpty()) continue;
        commands_.push_back({a, groupOf(a->objectName()), a->shortcuts()});
        hints_[a] = {a->text(), a->iconText(), a->toolTip(), {}};
    }
    for (const auto& [command, button] : {std::pair{"actionSolids", "solidAll"}, std::pair{"snapToggle", "snapButton"}})
        if (auto *a = owner->findChild<QAction*>(command); a)
            if (auto* b = owner->findChild<QAbstractButton*>(button)) hints_[a].buttons.push_back({b, {b->text(), b->toolTip()}});
    const auto take = [this](int key, const char* group, const QString& text) { fixed_.push_back({QKeySequence(key), tr(group), text}); };
    take(Qt::Key_X, "Desenho", tr("Travar a direção X"));
    take(Qt::Key_Y, "Desenho", tr("Travar a direção Y"));
    take(Qt::Key_Z, "Desenho", tr("Travar a direção Z"));
    take(Qt::Key_Tab, "Desenho", tr("Ir para os campos de coordenadas"));
    take(Qt::Key_Return, "Desenho", tr("Confirmar o que está sendo desenhado ou colado"));
    take(Qt::Key_Escape, "Desenho", tr("Cancelar o que está em andamento"));
    take(Qt::Key_0, "Desenho", tr("Começar a digitar uma medida"));
    take(Qt::Key_9, "Desenho", tr("Começar a digitar uma medida"));
    take(Qt::Key_Minus, "Desenho", tr("Começar a digitar uma medida negativa"));
    take(Qt::Key_Comma, "Desenho", tr("Vírgula da medida"));
    take(Qt::Key_Period, "Desenho", tr("Vírgula da medida"));
}

QStringList Hotkeys::groups() {
    QStringList out;
    for (const auto& g : kGroups) out << tr(g.name);
    return out;
}

QStringList Hotkeys::known() {
    QStringList out;
    for (const auto& g : kGroups)
        for (const char* name : g.commands) out << QString::fromLatin1(name);
    return out;
}

QString Hotkeys::groupOf(const QString& command) {
    for (const auto& g : kGroups)
        if (std::any_of(g.commands.begin(), g.commands.end(), [&](const char* name) { return command == QLatin1String(name); })) return tr(g.name);
    return {};
}

QString Hotkeys::label(const QAction* action) {
    // Desfazer e Refazer trazem no texto o que vão desfazer.
    if (action->objectName() == "actionUndo") return tr("Desfazer");
    if (action->objectName() == "actionRedo") return tr("Refazer");
    QString text = action->text();
    text.remove('&');
    if (text.endsWith("...")) text.chop(3);
    for (const auto& key : action->shortcuts()) text.remove(" (" + native(key) + ")");
    return text;
}

QString Hotkeys::shown(const QList<QKeySequence>& keys) {
    QStringList out;
    for (const auto& key : keys)
        if (!key.isEmpty()) out << native(key);
    return out.join(tr(" ou "));
}

const Hotkeys::Command* Hotkeys::find(const QAction* action) const {
    for (const auto& c : commands_)
        if (c.action == action) return &c;
    return nullptr;
}

bool Hotkeys::changed(const QAction* action) const {
    const auto* c = find(action);
    return c && c->action->shortcuts() != c->usual;
}

QAction* Hotkeys::user(const QKeySequence& key, const QAction* except) const {
    if (key.isEmpty()) return nullptr;
    for (const auto& c : commands_)
        if (c.action != except && c.action->shortcuts().contains(key)) return c.action;
    return nullptr;
}

QString Hotkeys::refusal(const QKeySequence& key) const {
    if (key.isEmpty()) return {};
    if (key.count() != 1) return tr("Use uma tecla só, ou uma combinação com Ctrl, Shift ou Alt.");
    const auto stroke = key[0];
    const int code = stroke.key();
    const auto with = stroke.keyboardModifiers() & ~Qt::KeypadModifier;
    if (code == Qt::Key_unknown || code == Qt::Key_Control || code == Qt::Key_Shift || code == Qt::Key_Alt || code == Qt::Key_Meta || code == Qt::Key_AltGr)
        return tr("Falta a tecla que acompanha Ctrl, Shift ou Alt.");
    if (with & Qt::MetaModifier) return tr("As combinações com a tecla Windows são do próprio Windows.");
    if (!(with & (Qt::ControlModifier | Qt::AltModifier)))
        for (const auto& f : fixed_)
            if (f.key[0].key() == code || (code == Qt::Key_Enter && f.key[0].key() == Qt::Key_Return) || (code == Qt::Key_Backtab && f.key[0].key() == Qt::Key_Tab))
                return tr("%1 é fixa: %2.").arg(native(f.key), f.text.left(1).toLower() + f.text.mid(1));
    if (with == Qt::AltModifier) {
        if (code == Qt::Key_F4 || code == Qt::Key_Tab || code == Qt::Key_Escape || code == Qt::Key_Space) return tr("Essa combinação é do próprio Windows.");
        if (code >= Qt::Key_A && code <= Qt::Key_Z) return tr("Alt com uma letra abre os menus. Use Ctrl, Shift ou Ctrl+Alt.");
    }
    return {};
}

void Hotkeys::set(QAction* action, const QList<QKeySequence>& keys) {
    if (action->shortcuts() == keys) return;
    action->setShortcuts(keys);
    hints(action), save(action);
}

void Hotkeys::hints(QAction* action) {
    const auto* c = find(action);
    if (!c || !hints_.contains(action)) return;
    const auto& h = hints_[action];
    const auto now = action->shortcuts();
    const QString fresh = now.isEmpty() ? QString() : native(now.first());
    const auto with = [&](QString text) {
        if (c->usual.isEmpty()) return text;
        const QString old = " (" + native(c->usual.first()) + ")";
        // Sem tecla de fábrica no texto, ele fica como está: o menu mostra a tecla ao lado.
        return text.replace(old, fresh.isEmpty() ? QString() : " (" + fresh + ")");
    };
    if (h.text.contains('(') && action->objectName() != "actionUndo" && action->objectName() != "actionRedo") action->setText(with(h.text));
    action->setIconText(with(h.icon));
    action->setToolTip(with(h.tip) + (c->usual.isEmpty() && !fresh.isEmpty() ? " (" + fresh + ")" : QString()));
    for (const auto& [button, texts] : h.buttons) button->setText(with(texts[0])), button->setToolTip(with(texts[1]));
}

void Hotkeys::save(const QAction* action) {
    if (!settings_) return;
    const QString path = "hotkeys/" + action->objectName();
    if (!changed(action)) return settings_->remove(path);
    QStringList keys;
    for (const auto& key : action->shortcuts()) keys << key.toString(QKeySequence::PortableText);
    settings_->setValue(path, keys.join('\t'));  // vazio: sem tecla
}

void Hotkeys::assign(QAction* action, const QKeySequence& key) {
    if (!find(action) || !refusal(key).isEmpty()) return;
    if (!key.isEmpty())
        while (auto* other = user(key, action)) {
            auto left = other->shortcuts();
            left.removeAll(key);
            set(other, left);
        }
    set(action, key.isEmpty() ? QList<QKeySequence>{} : QList<QKeySequence>{key});
}

void Hotkeys::restore(QAction* action) {
    const auto* c = find(action);
    if (!c) return;
    for (const auto& key : c->usual)
        while (auto* other = user(key, action)) {
            auto left = other->shortcuts();
            left.removeAll(key);
            set(other, left);
        }
    set(action, c->usual);
}

void Hotkeys::restoreAll() {
    for (const auto& c : commands_) set(c.action, c.usual);
}

void Hotkeys::attach(QSettings* settings) {
    settings_ = nullptr;
    std::vector<std::pair<QAction*, QList<QKeySequence>>> wanted;
    for (const auto& c : commands_) {
        const QString path = "hotkeys/" + c.action->objectName();
        if (!settings->contains(path)) continue;
        QList<QKeySequence> keys;
        for (const auto& text : settings->value(path).toString().split('\t', Qt::SkipEmptyParts))
            if (const QKeySequence key(text, QKeySequence::PortableText); refusal(key).isEmpty() && !key.isEmpty() && !keys.contains(key)) keys << key;
        wanted.push_back({c.action, keys});
    }
    // Primeiro todos largam as teclas; depois cada um pega a sua. O que o usuário escolheu vence a tecla de fábrica de um comando novo.
    for (const auto& [action, keys] : wanted) set(action, {});
    for (const auto& [action, keys] : wanted) {
        for (const auto& key : keys)
            while (auto* other = user(key, action)) {
                auto left = other->shortcuts();
                left.removeAll(key);
                set(other, left);
            }
        set(action, keys);
    }
    settings_ = settings;
}
}
