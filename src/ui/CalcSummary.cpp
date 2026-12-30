#include "ui/CalcSummary.h"

#include "core/materials/Material.h"

#include <QPainter>
#include <QSet>
#include <QStringList>
#include <algorithm>

namespace viga::ui {
CalcCounts calcCounts(const Document& document, const std::vector<Pending>& pending) {
    CalcCounts out;
    const auto& m = document.model();
    out.bars = static_cast<int>(m.elements().size());
    if (const auto& all = document.combined()) out.combinations = static_cast<int>(all->list.size());
    // Peça com erro de dados não chegou a ser verificada: aparece entre as que não passam.
    const auto done = [](const auto& list) { return static_cast<int>(std::count_if(list.begin(), list.end(), [](const auto& d) { return d.errors.empty(); })); };
    const auto doneIn = [](const auto& map) { return static_cast<int>(std::count_if(map.begin(), map.end(), [](const auto& item) { return item.second.errors.empty(); })); };
    out.beams = doneIn(document.designs()), out.columns = doneIn(document.columnDesigns()), out.footings = doneIn(document.footingDesigns());
    out.slabs = done(document.slabDesigns()), out.stairs = done(document.stairDesigns()), out.works = done(document.workDesigns()), out.joints = done(document.jointDesigns());
    QSet<int> checked;
    for (const auto& [id, detail] : m.details())
        if (document.designs().count(id) || document.columnDesigns().count(id))
            for (int bar : detail.elements) checked.insert(bar);
    for (const auto& d : document.steelDesigns()) {
        if (!d.verified()) continue;
        ++out.steel;
        for (int bar : d.elements) checked.insert(bar);
    }
    out.unchecked = out.bars - static_cast<int>(checked.size());
    for (const auto& item : pending) ++(item.level == Pending::Level::Fails ? out.fails : item.level == Pending::Level::Todo ? out.todo : out.attention);
    return out;
}

QString calcSummary(const CalcCounts& c, double seconds) {
    const auto some = [](int n, const char* one, const char* many) { return QString::number(n) + ' ' + QString::fromUtf8(n == 1 ? one : many); };
    const auto joined = [](const QStringList& parts) { return parts.size() < 2 ? parts.join("") : parts.mid(0, parts.size() - 1).join(", ") + " e " + parts.last(); };
    QString out = QString("Calculado em %1 s: ").arg(QString::number(std::max(seconds, 0.1), 'f', 1).replace('.', ',')) + some(c.bars, "barra", "barras") + ", " +
                  (c.combinations ? some(c.combinations, "combinação", "combinações") : QString("sem combinações")) + ".";
    QStringList pieces;
    for (const auto& [n, one, many] : {std::tuple{c.beams, "viga", "vigas"}, std::tuple{c.columns, "pilar", "pilares"}, std::tuple{c.slabs, "laje", "lajes"}, std::tuple{c.footings, "fundação", "fundações"},
                                       std::tuple{c.stairs, "escada", "escadas"}, std::tuple{c.steel, "barra de aço", "barras de aço"}, std::tuple{c.joints, "ligação de aço", "ligações de aço"},
                                       std::tuple{c.works, "obra à parte (muro, reservatório ou consolo)", "obras à parte (muros, reservatórios e consolos)"}})
        if (n) pieces << some(n, one, many);
    out += pieces.isEmpty() ? QString(" Nenhuma peça verificada.") : " Peças verificadas: " + joined(pieces) + ".";
    out += c.fails ? " " + some(c.fails, "item não passa.", "itens não passam.") : pieces.isEmpty() ? QString() : QString(" Tudo o que foi verificado passa.");
    QStringList left;
    if (c.unchecked) left << some(c.unchecked, "barra sem verificação de resistência", "barras sem verificação de resistência");
    if (c.todo) left << some(c.todo, "item por fazer", "itens por fazer");
    if (c.attention) left << some(c.attention, "aviso", "avisos");
    if (!left.isEmpty()) out += " Ficou de fora ou pede atenção: " + joined(left) + ".";
    return out;
}

CalcSummary::CalcSummary(Document* document, QWidget* parent) : QPushButton(parent), document_(document) {
    setObjectName("calcSummary");
    setFlat(true);
    setCursor(Qt::PointingHandCursor);
    setFocusPolicy(Qt::NoFocus);
    setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    hide();
}

QSize CalcSummary::minimumSizeHint() const { return {40, fontMetrics().height() + 8}; }

void CalcSummary::refresh(const std::vector<Pending>& pending) {
    if (!document_->solved()) return hide();
    // O tempo é o do cálculo até as listas ficarem prontas; mudar uma opção depois não o altera.
    if (calculation_ != document_->calculations()) calculation_ = document_->calculations(), seconds_ = document_->sinceCalculation();
    const auto counts = calcCounts(*document_, pending);
    ink_ = counts.fails ? QColor(180, 30, 30) : counts.unchecked || counts.todo ? QColor(150, 85, 0) : QColor(35, 110, 60);
    line_ = calcSummary(counts, seconds_);
    setAccessibleName(line_);
    setToolTip(line_ + "\n\n" + tr("Clique para abrir a lista do que falta."));
    show();
    update();
}

void CalcSummary::paintEvent(QPaintEvent*) {
    QPainter p(this);
    if (underMouse()) p.fillRect(rect(), palette().color(QPalette::AlternateBase));
    p.setPen(ink_);
    p.drawText(rect().adjusted(8, 0, -8, 0), Qt::AlignVCenter | Qt::AlignLeft, fontMetrics().elidedText(line_, Qt::ElideRight, width() - 16));
}
}
