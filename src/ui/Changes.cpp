#include "ui/Changes.h"

#include "core/slabs/Slabs.h"
#include "ui/WrapRows.h"

#include <QDialogButtonBox>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QScreen>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
#include <set>

namespace viga::ui {
namespace {
QString number(double v, int digits) { return QString::number(v, 'f', digits).replace('.', ','); }
QString bar(double diameter) { return QString::fromUtf8("φ") + number(diameter * 1000, std::abs(diameter * 1e4 - std::round(diameter * 1e3) * 10) < 1e-3 ? 0 : 1); }
}

std::vector<Change> changesOf(const Document& document, int rules) {
    using Level = Change::Level;
    const auto& m = document.model();
    std::vector<Change> out;
    const auto add = [&](Level level, int id, const QString& what, const QString& why) {
        out.push_back({level, id, QString::fromStdString(m.elementNames(m.details().at(id).elements)), what, why});
    };
    for (const auto& [id, d] : document.designs()) {
        if (rules >= 37) break;
        if (!m.details().count(id) || !d.errors.empty()) continue;
        if (!d.crossings.empty()) {
            QStringList where;
            for (const auto& c : d.crossings)
                if (!c.bottom) where << QObject::tr("%1 mm em x = %2 m, sob a %3").arg(number(c.loss * 1000, 1), number(c.x, 2), QString::fromStdString(m.elementNames({c.over})));
            if (!where.isEmpty()) add(d.ok() ? Level::Safety : Level::Fails, id, QObject::tr("Barras de cima mais baixas no apoio: %1.").arg(where.join("; ")),
                QObject::tr("Onde duas vigas se cruzam, as barras de cima de uma passam por baixo das da outra. Antes a altura útil era a inteira nas duas."));
        }
        if (d.most[0] || d.most[1])
            add(Level::Steel, id, QObject::tr("Menos barras por camada."), QObject::tr("O arranjo anterior não passava entre as barras do pilar."));
    }
    if (rules < 53) {
        for (const auto& [id, d] : document.designs()) {
            if (!m.details().count(id) || !d.errors.empty()) continue;
            QStringList where;
            for (const auto& c : d.crossings)
                if (c.bottom) where << QObject::tr("%1 mm em x = %2 m, sobre a %3").arg(number(c.loss * 1000, 0), number(c.x, 2), QString::fromStdString(m.elementNames({c.over})));
            if (!where.isEmpty())
                add(d.ok() ? Level::Steel : Level::Fails, id, QObject::tr("Barras de baixo mais altas no nó: %1.").arg(where.join("; ")),
                    QObject::tr("Em vigas de mesma altura, as barras de baixo de uma passam por cima das da outra. Antes as duas ficavam no mesmo lugar."));
            if (d.slabSink > 0)
                add(d.ok() ? Level::Safety : Level::Fails, id, QObject::tr("Barras de cima %1 mm mais baixas em toda a viga.").arg(number(d.slabSink * 1000, 0)),
                    QObject::tr("As barras de cima da laje passam sobre as da viga. Antes não eram consideradas."));
            if (d.slabHung > 0)
                add(d.ok() ? Level::Safety : Level::Fails, id, QObject::tr("Estribos também penduram a laje (viga invertida)."),
                    QObject::tr("A laje chega embaixo da viga, e a carga dela precisa subir até o topo. Antes os estribos eram só para o cortante."));
        }
        for (const auto& [id, d] : document.columnDesigns()) {
            if (!m.details().count(id) || !d.errors.empty() || !d.top.checked) continue;
            if (!d.top.ok)
                add(Level::Fails, id, QObject::tr("As barras não ancoram no topo do pilar: pedem %1 cm e há %2 cm.").arg(number(std::ceil(d.top.needed * 100 - 1e-6), 0), number(d.top.available * 100, 0)),
                    QObject::tr("A ancoragem no último lance agora é conferida com a altura da viga ou da laje."));
            else if (d.top.longBend)
                add(Level::Steel, id, QObject::tr("Dobra comprida (35φ) no topo do pilar."), QObject::tr("A altura da viga ou da laje de cima não ancora as barras com o gancho comum."));
        }
    }
    for (const auto& [id, d] : document.columnDesigns()) {
        if (rules >= 38) break;
        if (!m.details().count(id) || !d.errors.empty()) continue;
        // Pisos em que só a laje, sem viga, segura o pilar.
        std::set<long> held;
        for (int bar : m.details().at(id).elements)
            for (int node : {m.elements().at(bar).start, m.elements().at(bar).end}) {
                const auto around = m.elementsOf(node);
                const bool beam = std::any_of(around.begin(), around.end(), [&](int other) { return m.level(other); });
                if (!beam && !m.supports().count(node) && slabs::touchesSlab(m, node)) held.insert(std::lround(m.point3d(node).z * 100));
            }
        if (!held.empty())
            add(Level::Steel, id, QObject::tr("Preso pela laje em %1 piso(s) sem viga: o comprimento de flambagem passou a ser o do andar.").arg(held.size()),
                QObject::tr("A laje segura o topo e o pé do pilar no plano do piso. Antes só vigas e apoios contavam."));
    }
    for (const auto& [id, d] : document.columnDesigns()) {
        if (rules >= 36) break;
        if (!m.details().count(id) || !d.errors.empty()) continue;
        QStringList taller;
        for (std::size_t i = 0; i < d.lances.size(); ++i) {
            const auto& l = d.lances[i];
            if (std::count_if(d.lances.begin(), d.lances.end(), [&](const auto& o) { return o.storey == l.storey; }) > 1)
                taller << QObject::tr("lance %1: %2 m").arg(i + 1).arg(number(l.le, 2));
        }
        if (!taller.isEmpty())
            add(d.ok() ? Level::Safety : Level::Fails, id, QObject::tr("Comprimento de flambagem maior (%1).").arg(taller.join("; ")),
                QObject::tr("A seção muda no meio do andar. Antes cada trecho era calculado como se fosse travado na mudança; agora vale o andar inteiro."));
        if (!d.lances.empty() && d.lances.back().cantilever && d.lances.back().storey > 0)
            add(d.ok() ? Level::Safety : Level::Fails, id, QObject::tr("Último lance em balanço: comprimento de flambagem de %1 m.").arg(number(d.lances.back().le, 2)),
                QObject::tr("O topo não tem viga nem apoio que o segure. Antes o lance era calculado como preso em cima e embaixo."));
        int starters = 0, stops = 0, cranks = 0;
        for (const auto& t : d.transitions) starters += t.starters, stops += t.count(concrete::BarFate::Stop), cranks += t.count(concrete::BarFate::Crank);
        if (starters)
            add(Level::Safety, id, QObject::tr("%1 arranque(s) entre lances.").arg(starters),
                QObject::tr("O lance de cima tem mais aço que o que chega de baixo. Antes a emenda no pé dele ficava com menos barras que o necessário."));
        if (stops || cranks)
            add(Level::Steel, id, QObject::tr("%1 barra(s) param com gancho e %2 desviam na passagem entre lances.").arg(stops).arg(cranks),
                QObject::tr("Antes todas subiam retas para o lance seguinte, mesmo sem caber na seção de cima."));
    }
    for (const auto& [id, d] : document.designs()) {
        if (rules >= 36) break;
        if (!m.details().count(id) || !d.errors.empty()) continue;
        for (const auto& a : d.anchors) {
            const QString where = QObject::tr("%1 (x = %2 m)").arg(QString::fromStdString(m.elementNames({a.element})), number(a.x, 2));
            if (!a.ok)
                add(Level::Fails, id, QObject::tr("%1 não ancora em %2: pede %3 cm e há %4 cm.").arg(bar(a.diameter), where, number(std::ceil(a.needed * 100 - 1e-6), 0), number(a.available * 100, 0)),
                    QObject::tr("A ancoragem agora é conferida com a largura real do apoio. Antes era só um aviso para você conferir."));
            else if (a.hairpins || a.longBend)
                add(Level::Steel, id, (a.hairpins ? QObject::tr("Grampos em %1.") : QObject::tr("Dobra comprida (35φ) em %1.")).arg(where),
                    QObject::tr("O gancho comum não cabe na largura do apoio."));
        }
        int layers = 1;
        bool corner = false;
        for (const auto& b : d.bars) {
            if (b.face == concrete::Face::Top && b.layer == 1 && !b.hanger && d.phiHanger > 0) corner = true;
            if (b.face == concrete::Face::Bottom || b.face == concrete::Face::Top) layers = std::max(layers, b.layer);
        }
        QStringList what, why;
        if (d.phiBottom2 > 0 || d.phiTop2 > 0) what << QObject::tr("duas bitolas"), why << QObject::tr("a mistura poupa aço ou uma camada");
        if (layers > 1) what << QObject::tr("2ª camada nas pernas do estribo"), why << QObject::tr("a barra precisa de onde ser amarrada, e o vibrador, de vão para passar");
        if (corner) what << QObject::tr("negativas nos cantos do estribo, emendadas com o porta-estribo"), why << QObject::tr("as barras mais grossas ficam onde o estribo as segura");
        if (std::any_of(d.holders.begin(), d.holders.end(), [](const auto& s) { return s.kind != concrete::SupportKind::Point; }))
            what << QObject::tr("barras até a face de fora dos apoios das pontas"), why << QObject::tr("o comprimento real, antes contado só até o eixo");
        if (what.isEmpty()) continue;
        what[0][0] = what[0][0].toUpper(), why[0][0] = why[0][0].toUpper();
        add(Level::Steel, id, what.join("; ") + ".", why.join("; ") + ".");
    }
    for (const auto& d : document.slabDesigns()) {
        if (rules >= 40) break;
        if (!d.errors.empty() || d.meshed) continue;
        const auto& f = d.field;
        QStringList sides;
        for (int e = 0; e < 4; ++e) {
            if (!(d.averaged[static_cast<std::size_t>(e)] > 0)) continue;
            // O valor de antes: o maior da malha neste lado.
            double before = 0;
            for (int k = 0; k <= (e % 2 ? f.ny : f.nx); ++k)
                before = std::max(before, e % 2 ? -f.at(e == 1 ? f.nx : 0, k).mx[0] : -f.at(k, e ? f.ny : 0).my[0]);
            const double now = d.top[static_cast<std::size_t>(e)];
            if (before > 1.02 * now)
                sides << QObject::tr("%1: %2 em vez de %3 kN·m/m").arg(QString::fromUtf8(slabs::kEdgeNames[e]), number(now / 1000, 1), number(before / 1000, 1));
        }
        if (!sides.isEmpty())
            out.push_back({d.ok() ? Level::Steel : Level::Fails, -d.id, QString("L%1").arg(d.id), QObject::tr("Momento negativo menor (%1).").arg(sides.join("; ")),
                           QObject::tr("Outra viga termina nesse apoio, e ali o momento calculado crescia sem limite num ponto só. Agora vale a média numa faixa.")});
    }
    std::stable_sort(out.begin(), out.end(), [](const Change& a, const Change& b) { return a.level < b.level; });
    return out;
}

ChangesDialog::ChangesDialog(const Document& document, QWidget* parent) : QDialog(parent) {
    setObjectName("changesDialog");
    setAttribute(Qt::WA_DeleteOnClose);
    setWindowTitle(tr("O que as regras de armação mudaram neste projeto"));
    QSize size(980, 560);
    if (const auto* display = screen()) size = size.boundedTo(display->availableGeometry().size() - QSize(40, 60));
    resize(size);
    const int rules = document.project().rules;
    const auto list = changesOf(document, rules < persistence::kDetailingRules ? rules : 0);
    count_ = static_cast<int>(list.size());
    int fails = 0, safety = 0;
    for (const auto& c : list) fails += c.level == Change::Level::Fails, safety += c.level == Change::Level::Safety;
    auto* text = new QLabel(tr("Este projeto foi gravado com regras de armação anteriores e acabou de ser recalculado com as de agora. "
                               "<b>%1 item(ns) deixaram de passar</b>, %2 mudaram por correção a favor da segurança e %3 só na armação. "
                               "Nada do que você desenhou foi alterado. Depois de salvar, este aviso não aparece mais; a lista continua em "
                               "Analisar > O que mudou na armação.").arg(fails).arg(safety).arg(count_ - fails - safety));
    text->setWordWrap(true);
    text->setObjectName("changesSummary");
    auto* tree = new QTreeWidget;
    tree->setObjectName("changesList");
    tree->setHeaderLabels({tr("Tipo"), tr("Peça"), tr("O que mudou"), tr("Por quê")});
    tree->setRootIsDecorated(false);
    tree->setAlternatingRowColors(true);
    tree->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    tree->header()->setSectionResizeMode(2, QHeaderView::Stretch);
    tree->header()->setSectionResizeMode(3, QHeaderView::Stretch);
    tree->setColumnWidth(1, 150);
    for (const auto& c : list) {
        const QString level = c.level == Change::Level::Fails ? tr("Não passa") : c.level == Change::Level::Safety ? tr("Segurança") : tr("Armação");
        auto* row = new QTreeWidgetItem(tree, {level, c.piece, c.what, c.why});
        row->setData(0, Qt::UserRole, c.detail);
        row->setForeground(0, c.level == Change::Level::Fails ? QColor(200, 30, 30) : c.level == Change::Level::Safety ? QColor(170, 105, 0) : QColor(30, 95, 200));
        for (int k = 0; k < 4; ++k) row->setTextAlignment(k, Qt::AlignLeft | Qt::AlignTop), row->setToolTip(k, row->text(k));
    }
    wrapRows(tree);
    connect(tree, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* item) { emit goTo(item->data(0, Qt::UserRole).toInt()); });
    auto* buttons = new QDialogButtonBox;
    buttons->addButton(tr("Fechar"), QDialogButtonBox::RejectRole);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    auto* layout = new QVBoxLayout(this);
    layout->addWidget(text);
    layout->addWidget(tree, 1);
    layout->addWidget(buttons);
}
}
