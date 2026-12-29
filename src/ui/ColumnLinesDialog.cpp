#include "ui/ColumnLinesDialog.h"

#include "core/units/Number.h"
#include "ui/PresetItems.h"

#include <QCheckBox>
#include <QComboBox>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QListWidget>
#include <QPainter>
#include <QPushButton>
#include <QTableWidget>
#include <QToolButton>
#include <QVBoxLayout>
#include <cmath>
#include <set>

namespace viga::ui {
namespace {
QString decimal(double v, int places = 2) { return QString::number(v, 'f', places).replace('.', ','); }
QString centimetres(double v) { return QString::fromStdString(units::formatDecimal(std::round(v * 1e4) / 1e2)); }
constexpr int kFollow = 0, kMixed = 1 << 29;

// Deslocamento do centro de cada trecho em relação ao de baixo, nos eixos da seção.
std::array<double, 2> stepOf(const model::StructuralModel& m, const building::ColumnLine& line, std::size_t stretch, std::array<int, 2> faces) {
    if (!stretch) return {0, 0};
    const auto below = building::sidesOf(m, line, line.stretches[stretch - 1].bars.back()), above = building::sidesOf(m, line, line.stretches[stretch].bars.front());
    if (!below || !above) return {0, 0};
    return {faces[0] * ((*below)[0] - (*above)[0]) / 2, faces[1] * ((*below)[1] - (*above)[1]) / 2};
}
}

QString placeName(building::Place place) {
    switch (place) {
        case building::Place::Inside: return QObject::tr("interno");
        case building::Place::Edge: return QObject::tr("fachada");
        case building::Place::Corner: return QObject::tr("canto");
        case building::Place::InnerCorner: return QObject::tr("quina interna");
        case building::Place::Shaft: return QObject::tr("elevador");
        case building::Place::Unknown: break;
    }
    return QObject::tr("sem piso em volta");
}

// As seções do pilar umas sobre as outras, em planta, do térreo (mais escura) ao topo.
class ColumnPlan : public QWidget {
public:
    explicit ColumnPlan(QWidget* parent = nullptr) : QWidget(parent) {
        setObjectName("columnPlan");
        setMinimumSize(150, 130);
    }
    std::vector<QRectF> sections;  // em metros, y para cima
    std::array<int, 2> plan{};

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.fillRect(rect(), Qt::white);
        p.setPen(QColor(200, 205, 214));
        p.drawRect(rect().adjusted(0, 0, -1, -1));
        if (sections.empty()) return;
        QRectF all;
        for (const auto& s : sections) all = all.isNull() ? s : all.united(s);
        const double k = std::min((width() - 24) / all.width(), (height() - 24) / all.height());
        const auto map = [&](const QRectF& s) {
            const QPointF c((s.center().x() - all.center().x()) * k + width() / 2.0, height() / 2.0 - (s.center().y() - all.center().y()) * k);
            return QRectF(c.x() - s.width() * k / 2, c.y() - s.height() * k / 2, s.width() * k, s.height() * k);
        };
        for (std::size_t i = 0; i < sections.size(); ++i) {
            const int tone = sections.size() < 2 ? 150 : 150 + static_cast<int>(80 * i / (sections.size() - 1));
            p.setPen(QPen(QColor(70, 84, 110), 1.2));
            p.setBrush(QColor(tone, tone + 6, std::min(255, tone + 16)));
            p.drawRect(map(sections[i]));
        }
        // A face que fica no mesmo plano.
        const QRectF top = map(sections.front());
        p.setPen(QPen(QColor(214, 96, 0), 3.5));
        if (plan[0]) p.drawLine(QPointF(plan[0] > 0 ? top.right() : top.left(), top.top() - 6), QPointF(plan[0] > 0 ? top.right() : top.left(), top.bottom() + 6));
        if (plan[1]) p.drawLine(QPointF(top.left() - 6, plan[1] > 0 ? top.top() : top.bottom()), QPointF(top.right() + 6, plan[1] > 0 ? top.top() : top.bottom()));
    }
};

ColumnLinesDialog::ColumnLinesDialog(Document* document, View3D* view, QWidget* parent) : QDialog(parent), document_(document), view_(view) {
    setObjectName("columnLinesDialog");
    setWindowTitle(tr("Pilares do térreo ao topo"));
    resize(760, 560);
    auto* layout = new QVBoxLayout(this);
    auto* text = new QLabel(tr("Escolha um ou mais pilares, aqui ou no desenho. Ao trocar a seção de um trecho, os de cima acompanham até "
                               "o próximo que você definir."));
    text->setWordWrap(true);
    layout->addWidget(text);
    auto* columns = new QHBoxLayout;
    layout->addLayout(columns, 1);

    auto* left = new QVBoxLayout;
    columns->addLayout(left, 1);
    place_ = new QComboBox;
    place_->setObjectName("linePlace");
    place_->addItem(tr("Todos os pilares"), -1);
    for (const auto p : {building::Place::Edge, building::Place::Corner, building::Place::InnerCorner, building::Place::Shaft, building::Place::Inside})
        place_->addItem(tr("Só: %1").arg(placeName(p)), static_cast<int>(p));
    left->addWidget(place_);
    list_ = new QListWidget;
    list_->setObjectName("lineList");
    list_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    list_->setToolTip(tr("Com Ctrl ou Shift, escolha vários. Ctrl+A: todos da lista."));
    left->addWidget(list_, 1);

    const auto button = [](const QString& label, const char* name, const QString& tip) {
        auto* b = new QPushButton(label);
        b->setObjectName(name);
        b->setAutoDefault(false);
        b->setToolTip(tip);
        return b;
    };
    auto* right = new QVBoxLayout;
    columns->addLayout(right, 2);
    table_ = new QTableWidget(0, 3);
    table_->setObjectName("lineTable");
    table_->setHorizontalHeaderLabels({tr("Trecho (m)"), tr("Seção"), tr("Repare")});
    table_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    table_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Interactive);
    table_->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
    table_->setColumnWidth(1, 190);
    table_->verticalHeader()->hide();
    table_->setSelectionMode(QAbstractItemView::NoSelection);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->setWordWrap(true);
    right->addWidget(table_, 1);
    auto* options = new QHBoxLayout;
    carry_ = new QCheckBox(tr("Os trechos de cima acompanham"));
    carry_->setObjectName("lineCarry");
    carry_->setChecked(true);
    carry_->setToolTip(tr("Desmarcado, a troca vale só para o trecho escolhido."));
    link_ = button(tr("Vincular"), "lineLink", tr("Os trechos com a mesma seção do de baixo passam a segui-lo. Nenhuma seção muda agora."));
    unlink_ = button(tr("Soltar"), "lineUnlink", tr("Cada trecho fica com a seção que tem, sem seguir o de baixo."));
    options->addWidget(carry_);
    options->addStretch();
    options->addWidget(link_);
    options->addWidget(unlink_);
    right->addLayout(options);

    auto* group = new QGroupBox(tr("Alinhamento onde a seção muda (em planta, pilar inteiro)"));
    right->addWidget(group);
    auto* aligned = new QHBoxLayout(group);
    auto* cells = new QGridLayout;
    cells->setSpacing(2);
    const char* names[3][3] = {{"canto de cima, à esquerda", "face de cima", "canto de cima, à direita"},
                               {"face da esquerda", "pelo centro", "face da direita"},
                               {"canto de baixo, à esquerda", "face de baixo", "canto de baixo, à direita"}};
    for (int row = 0; row < 3; ++row)
        for (int column = 0; column < 3; ++column) {
            const std::array<int, 2> plan{column - 1, 1 - row};
            auto* b = new QToolButton;
            b->setObjectName(QString("lineAlign%1").arg(row * 3 + column));  // 0 a 8, da esquerda para a direita e de cima para baixo
            b->setCheckable(true);
            b->setFixedSize(34, 30);
            b->setText(row == 1 && column == 1 ? "+" : row != 1 && column != 1 ? QString::fromUtf8(row ? (column ? "◢" : "◣") : (column ? "◥" : "◤"))
                                                                               : QString::fromUtf8(row == 0 ? "▔" : row == 2 ? "▁" : column ? "▕" : "▏"));
            b->setToolTip(tr("Alinhar: %1").arg(QString::fromUtf8(names[row][column])));
            cells->addWidget(b, row, column);
            grid_[plan] = b;
            connect(b, &QToolButton::clicked, this, [this, plan] {
                std::map<int, std::array<int, 2>> wanted;
                for (int id : chosen()) wanted[id] = plan;
                document_->alignColumns(wanted);
                fillAlignment();
            });
        }
    aligned->addLayout(cells);
    plan_ = new ColumnPlan;
    aligned->addWidget(plan_);
    auto* told = new QVBoxLayout;
    aligned->addLayout(told, 1);
    advice_ = new QLabel;
    advice_->setObjectName("lineAdvice");
    advice_->setWordWrap(true);
    told->addWidget(advice_, 1);
    use_ = button(tr("Usar a sugestão"), "lineUse", tr("Em cada pilar escolhido, a sugestão dele: face de fora na fachada, canto de fora no canto, face do poço "
                                                       "junto ao elevador e centro nos internos."));
    told->addWidget(use_);

    state_ = new QLabel;
    state_->setObjectName("lineState");
    state_->setWordWrap(true);
    layout->addWidget(state_);
    auto* close = button(tr("Fechar"), "lineClose", {});
    auto* last = new QHBoxLayout;
    last->addStretch();
    last->addWidget(close);
    layout->addLayout(last);

    connect(close, &QPushButton::clicked, this, &QDialog::close);
    connect(place_, &QComboBox::activated, this, [this] {
        refresh();
        if (place_->currentData().toInt() >= 0) list_->selectAll();
    });
    connect(list_, &QListWidget::itemSelectionChanged, this, [this] {
        if (filling_) return;
        filling_ = true;
        QSet<int> bars;
        for (const auto* line : lines()) bars.unite(QSet<int>(line->bars.begin(), line->bars.end()));
        document_->select({}, bars);
        filling_ = false;
        showChosen();
    });
    connect(link_, &QPushButton::clicked, this, [this] { document_->linkColumns(chosen(), true); });
    connect(unlink_, &QPushButton::clicked, this, [this] { document_->linkColumns(chosen(), false); });
    connect(use_, &QPushButton::clicked, this, [this] {
        std::map<int, std::array<int, 2>> wanted;
        const auto ids = chosen();
        for (std::size_t i = 0; i < document_->columnLines().size(); ++i)
            if (const int id = document_->columnLines()[i].bars.front(); ids.contains(id) && document_->columnPositions()[i].place != building::Place::Unknown)
                wanted[id] = document_->columnPositions()[i].plan;
        document_->alignColumns(wanted);
        fillAlignment();
    });
    connect(document_, &Document::changed, this, [this] { if (isVisible()) refresh(); });
    connect(document_, &Document::resultsChanged, this, [this] { if (isVisible()) fillTable(), fillAlignment(); });
    connect(document_, &Document::selectionChanged, this, [this] { if (isVisible() && !filling_) fromDrawing(); });
}

void ColumnLinesDialog::showEvent(QShowEvent* event) {
    QDialog::showEvent(event);
    refresh();
    fromDrawing();
}

void ColumnLinesDialog::hideEvent(QHideEvent* event) {
    view_->canvas()->setFaceMarks({});
    QDialog::hideEvent(event);
}

QSet<int> ColumnLinesDialog::chosen() const {
    QSet<int> out;
    for (const auto* item : list_->selectedItems()) out << item->data(Qt::UserRole).toInt();
    return out;
}

std::vector<const building::ColumnLine*> ColumnLinesDialog::lines() const {
    std::vector<const building::ColumnLine*> out;
    const auto ids = chosen();
    for (const auto& line : document_->columnLines())
        if (ids.contains(line.bars.front())) out.push_back(&line);
    return out;
}

QString ColumnLinesDialog::nameOf(const building::ColumnLine& line) const {
    return QString::fromStdString(document_->model().elementName(line.bars.front()));
}

void ColumnLinesDialog::refresh() {
    const bool was = std::exchange(filling_, true);
    const auto kept = chosen();
    list_->clear();
    const int only = place_->currentData().toInt();
    std::vector<std::pair<QString, std::pair<int, QString>>> items;
    for (std::size_t i = 0; i < document_->columnLines().size(); ++i) {
        const auto& line = document_->columnLines()[i];
        const auto& at = document_->columnPositions()[i];
        if (only >= 0 && static_cast<int>(at.place) != only) continue;
        items.push_back({nameOf(line), {line.bars.front(), tr("%1 — %2%3  (%4; %5)").arg(nameOf(line), placeName(at.place), at.doubts.empty() ? QString() : QString("?"),
                                                                                    decimal(line.x), decimal(line.y))}});
    }
    sortByName(items);
    for (const auto& [name, item] : items) {
        auto* row = new QListWidgetItem(item.second, list_);
        row->setData(Qt::UserRole, item.first);
        row->setSelected(kept.contains(item.first));
    }
    filling_ = was;
    showChosen();
}

void ColumnLinesDialog::fromDrawing() {
    QSet<int> ids;
    for (int bar : document_->selectedElements())
        if (const auto* line = document_->columnLine(bar)) ids << line->bars.front();
    if (ids.isEmpty()) return;
    filling_ = true;
    for (int i = 0; i < list_->count(); ++i) list_->item(i)->setSelected(ids.contains(list_->item(i)->data(Qt::UserRole).toInt()));
    filling_ = false;
    showChosen();
}

void ColumnLinesDialog::showChosen() {
    fillTable();
    fillAlignment();
    marks();
}

void ColumnLinesDialog::fillTable() {
    const bool was = std::exchange(filling_, true);
    const auto& m = document_->model();
    const auto chosenLines = lines();
    // Uma linha por trecho; com vários pilares, os cortes de todos eles.
    std::set<long long> cuts;
    for (const auto* line : chosenLines)
        for (const auto& s : line->stretches) cuts.insert(std::llround(s.z0 * 1e4)), cuts.insert(std::llround(s.z1 * 1e4));
    std::vector<std::pair<double, double>> rows;
    for (auto it = cuts.begin(); it != cuts.end() && std::next(it) != cuts.end(); ++it) rows.emplace_back(*it / 1e4, *std::next(it) / 1e4);
    std::reverse(rows.begin(), rows.end());
    table_->setRowCount(static_cast<int>(rows.size()));
    for (int r = 0; r < table_->rowCount(); ++r) {
        const auto [z0, z1] = rows[static_cast<std::size_t>(r)];
        const double middle = (z0 + z1) / 2;
        table_->setItem(r, 0, new QTableWidgetItem(tr("%1 a %2").arg(decimal(z0), decimal(z1))));
        std::set<int> sections, inherited;
        bool first = true, none = true;
        QStringList warnings;
        double worst = 0;
        for (const auto* line : chosenLines) {
            const auto* s = line->at(middle);
            if (!s) continue;
            none = false;
            const auto index = static_cast<std::size_t>(s - line->stretches.data());
            const auto& bar = m.elements().at(s->bars.front());
            sections.insert(bar.section);
            inherited.insert(bar.follow);
            first = first && index == 0;
            if (!index) continue;
            const auto below = building::sidesOf(m, *line, line->stretches[index - 1].bars.back()), own = building::sidesOf(m, *line, s->bars.front());
            if (!below || !own) continue;
            const QString who = chosenLines.size() > 1 ? nameOf(*line) + ": " : QString();
            if ((*own)[0] > (*below)[0] + 1e-6 || (*own)[1] > (*below)[1] + 1e-6)
                warnings << who + tr("maior que o de baixo: a sobra fica sem apoio");
            const auto step = stepOf(m, *line, index, building::alignment(m, *line));
            const double e = std::hypot(step[0], step[1]);
            if (e < 1e-6 || e <= worst) continue;
            worst = e;
            warnings.erase(std::remove_if(warnings.begin(), warnings.end(), [](const QString& w) { return w.contains(tr("eixo anda")); }), warnings.end());
            QString told = who + tr("o eixo anda %1 cm").arg(centimetres(e));
            const auto design = document_->columnDesigns().find(m.detailOf(s->bars.front()));
            if (design != document_->columnDesigns().end())
                if (const auto* lance = design->second.lanceOf(s->bars.front()); lance && lance->nMax > 0)
                    told += tr(": M = N·e = %1 kN·m, já no cálculo").arg(decimal(lance->nMax * e / 1000, 1));
            warnings << told;
        }
        auto* box = new QComboBox;
        box->setObjectName(QString("lineSection%1").arg(r));
        if (!first) {
            QString name = tr("= a de baixo");
            if (inherited.count(1) && sections.size() == 1)
                if (const auto s = m.sections().find(*sections.begin()); s != m.sections().end()) name += " (" + QString::fromStdString(s->second.name) + ")";
            box->addItem(name, kFollow);
            box->insertSeparator(1);
        }
        const int before = box->count();
        QComboBox plain;
        addSections(&plain, m);
        for (int i = 0; i < plain.count(); ++i)
            if (plain.itemText(i).isEmpty()) box->insertSeparator(box->count());
            else box->addItem(plain.itemText(i), plain.itemData(i));
        Q_UNUSED(before);
        const bool follows = inherited == std::set<int>{1};
        int index = follows ? 0 : sections.size() == 1 && *sections.begin() && inherited.size() == 1 ? box->findData(*sections.begin()) : -1;
        if (index < 0) {
            box->insertItem(0, *sections.begin() || sections.size() > 1 ? tr("(vários)") : tr("(sem seção)"), kMixed);
            index = 0;
        }
        box->setCurrentIndex(index);
        box->setMaxVisibleItems(24);
        box->setEnabled(!none);
        connect(box, &QComboBox::activated, this, [this, box, middle](int i) {
            const int section = box->itemData(i).toInt();
            if (filling_ || section == kMixed) return;
            const auto ids = chosen();
            const bool carry = carry_->isChecked();
            // A tabela é refeita com a mudança: só depois que este campo terminar.
            QMetaObject::invokeMethod(this, [this, ids, middle, section, carry] {
                if (!document_->setStretch(ids, middle, section, carry)) refresh();
            }, Qt::QueuedConnection);
        });
        table_->setCellWidget(r, 1, box);
        auto* note = new QTableWidgetItem(warnings.join("\n"));
        note->setToolTip(warnings.join("\n"));
        if (!warnings.isEmpty()) note->setForeground(QColor(176, 84, 0));
        table_->setItem(r, 2, note);
    }
    table_->resizeRowsToContents();
    filling_ = was;
    for (auto* b : {link_, unlink_, use_}) b->setEnabled(!chosenLines.empty());
}

void ColumnLinesDialog::fillAlignment() {
    const auto& m = document_->model();
    const auto chosenLines = lines();
    std::set<std::array<int, 2>> now, advised;
    std::set<building::Place> places;
    QStringList doubts;
    for (std::size_t i = 0; i < document_->columnLines().size(); ++i) {
        const auto& line = document_->columnLines()[i];
        if (!chosen().contains(line.bars.front())) continue;
        now.insert(building::planFromFaces(m, line, building::alignment(m, line)));
        const auto& at = document_->columnPositions()[i];
        places.insert(at.place), advised.insert(at.plan);
        for (const auto& doubt : at.doubts)
            if (doubts.size() < 4) doubts << (chosenLines.size() > 1 ? nameOf(line) + ": " : QString()) + QString::fromStdString(doubt);
    }
    for (auto& [plan, b] : grid_) {
        b->setEnabled(!chosenLines.empty());
        b->setChecked(now.size() == 1 && *now.begin() == plan);
        const bool tip = advised.size() == 1 && *advised.begin() == plan && !places.count(building::Place::Unknown);
        b->setStyleSheet(tip ? "QToolButton { border: 2px solid #d66000; }" : QString());
    }
    QString text;
    if (chosenLines.empty()) text = tr("Nenhum pilar escolhido.");
    else if (places.size() > 1) text = tr("%1 pilares de posições diferentes. \"Usar a sugestão\" alinha cada um pela posição dele.").arg(chosenLines.size());
    else {
        const auto place = *places.begin();
        const QString subject = chosenLines.size() > 1 ? tr("%1 pilares: %2.").arg(chosenLines.size()).arg(placeName(place)) : tr("Parece ser: %1.").arg(placeName(place));
        text = subject + " " + (place == building::Place::Unknown ? tr("Escolha o alinhamento ao lado.")
                                : place == building::Place::Inside ? tr("Sugestão: pelo centro.")
                                : place == building::Place::Shaft  ? tr("Sugestão: a face do poço no mesmo plano, em laranja.")
                                                                   : tr("Sugestão: a face de fora no mesmo plano, em laranja."));
    }
    if (!doubts.isEmpty()) text += "\n" + tr("Confira: %1.").arg(doubts.join(".\n"));
    advice_->setText(text);

    plan_->sections.clear();
    plan_->plan = {};
    if (!chosenLines.empty()) {
        const auto& line = *chosenLines.front();
        const auto faces = building::alignment(m, line);
        plan_->plan = building::planFromFaces(m, line, faces);
        const bool turned = building::planFromFaces(m, line, {1, 0})[0] == 0;  // a largura fica ao longo de Y
        std::array<double, 2> centre{};
        for (std::size_t i = 0; i < line.stretches.size(); ++i) {
            const auto sides = building::sidesOf(m, line, line.stretches[i].bars.front());
            if (!sides) continue;
            const auto step = stepOf(m, line, i, faces);
            centre[0] += step[0], centre[1] += step[1];
            const auto z = building::planFromFaces(m, line, {1, 0}), y = building::planFromFaces(m, line, {0, 1});
            const double cx = centre[0] * z[0] + centre[1] * y[0], cy = centre[0] * z[1] + centre[1] * y[1];
            const double w = turned ? (*sides)[1] : (*sides)[0], h = turned ? (*sides)[0] : (*sides)[1];
            plan_->sections.push_back({cx - w / 2, cy - h / 2, w, h});
        }
    }
    plan_->update();
    int linked = 0;
    for (const auto* line : chosenLines)
        linked += std::any_of(line->bars.begin(), line->bars.end(), [&](int bar) { return m.elements().at(bar).follow; });
    state_->setText(chosenLines.empty() ? tr("%1 pilares no projeto.").arg(document_->columnLines().size())
                                        : tr("%1 escolhido(s), %2 vinculado(s).").arg(chosenLines.size()).arg(linked) +
                                              (document_->solved() ? QString() : " " + tr("Calcule (F5) para ver os momentos do desvio.")));
}

void ColumnLinesDialog::marks() {
    std::vector<Canvas3D::FaceMark> out;
    const auto& m = document_->model();
    const auto ids = chosen();
    for (std::size_t i = 0; i < document_->columnLines().size(); ++i) {
        const auto& line = document_->columnLines()[i];
        const auto& at = document_->columnPositions()[i];
        const auto sides = building::sidesOf(m, line, line.bars.front());
        if (!sides) continue;
        const bool turned = building::planFromFaces(m, line, {1, 0})[0] == 0;
        Canvas3D::FaceMark mark;
        mark.x = line.x, mark.y = line.y, mark.z0 = line.stretches.front().z0, mark.z1 = line.stretches.back().z1;
        mark.halfX = (turned ? (*sides)[1] : (*sides)[0]) / 2, mark.halfY = (turned ? (*sides)[0] : (*sides)[1]) / 2;
        mark.now = building::planFromFaces(m, line, building::alignment(m, line));
        mark.advised = at.plan;
        mark.doubt = !at.doubts.empty();
        mark.chosen = ids.contains(line.bars.front());
        out.push_back(mark);
    }
    view_->canvas()->setFaceMarks(std::move(out));
}
}
