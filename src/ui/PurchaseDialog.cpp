#include "ui/PurchaseDialog.h"

#include "core/actions/Walls.h"
#include "core/concrete/Bill.h"
#include "core/materials/Presets.h"
#include "core/concrete/Formulas.h"
#include "core/units/Number.h"
#include "ui/ResultsText.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScreen>
#include <QTableWidget>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
#include <set>

namespace viga::ui {
namespace {
enum { kName, kPerKilo, kPerBar, kWork, kFrom };
constexpr int kTable = Qt::UserRole + 1;  // o texto do preço de referência desta célula

QString plain(double value) { return QString::fromStdString(units::formatDecimal(value)); }
QString cents(double value) { return QString::number(value, 'f', 2).replace('.', ','); }
// Dinheiro com duas casas; o que o usuário digitou com mais casas não se arredonda.
QString price(double value) { return std::abs(value * 100 - std::round(value * 100)) < 1e-6 ? cents(value) : plain(std::round(value * 1e4) / 1e4); }
// "5,8" e "5,80" são o mesmo preço.
bool same(const QString& a, const QString& b) {
    const auto x = units::parseDecimal(a.trimmed().toStdString()), y = units::parseDecimal(b.trimmed().toStdString());
    return x && y && std::abs(*x - *y) < 1e-9;
}

QTableWidgetItem* fixedItem(const QString& text) {
    auto* item = new QTableWidgetItem(text);
    item->setFlags(Qt::ItemIsEnabled);
    return item;
}
}

PurchaseDialog::PurchaseDialog(Document* document, QWidget* parent) : QDialog(parent), document_(document) {
    setObjectName("purchaseDialog");
    setWindowTitle(tr("Preços e barra comercial"));
    QSize size(820, 760);
    if (const auto* display = screen()) size = size.boundedTo(display->availableGeometry().size() - QSize(40, 60));
    resize(size);
    const auto& p = document->purchase();
    const auto& m = document->model();

    stock_ = new QLineEdit(plain(p.stock));
    stock_->setObjectName("purchaseStock");
    stock_->setToolTip(tr("Comprimento da barra reta que se compra. No Brasil, o vergalhão vem com 12 m."));
    profile_ = new QLineEdit(plain(p.profileStock));
    profile_->setObjectName("purchaseProfileStock");
    profile_->setToolTip(tr("Chapa dobrada, tubos e cantoneiras: 6 m é o usual; 12 m sob encomenda. Os perfis laminados W, I e U contam com 12 m."));
    useful_ = new QLineEdit(plain(std::round(p.useful * 1000) / 10));
    useful_->setObjectName("purchaseUseful");
    useful_->setToolTip(tr("Pontas deste tamanho para cima aparecem como sobra aproveitável; as menores, como perda."));
    auto* form = new QFormLayout;
    form->addRow(tr("Barra comercial (m)"), stock_);
    form->addRow(tr("Barra dos perfis de aço (m)"), profile_);
    form->addRow(tr("Sobra aproveitável a partir de (cm)"), useful_);

    region_ = new QComboBox;
    region_->setObjectName("purchaseRegion");
    for (const auto& r : concrete::regions()) region_->addItem(tr("%1 (%2)").arg(QString::fromUtf8(r.name), QString::fromUtf8(concrete::kReferenceName)), QString(r.code));
    region_->addItem(tr("Nenhuma: só os preços que eu informar"), QString());
    region_->setCurrentIndex(std::max(0, region_->findData(QString::fromStdString(p.region))));
    region_->setToolTip(tr("Preços de referência da Caixa e do IBGE, com desoneração da folha, na capital e sem frete. Trocar de estado mantém os preços que você digitou."));
    walls_ = new QComboBox;
    walls_->setObjectName("purchaseWallType");
    for (int i = 0; i < static_cast<int>(actions::masonryTable().size()); ++i) walls_->addItem(QString::fromStdString(concrete::masonryName(i)));
    walls_->setCurrentIndex(p.wallType);
    walls_->setToolTip(tr("Para as paredes que só têm a carga: a área sai do peso deste tipo, com 2 cm de revestimento por face."));
    typed_ = new QCheckBox(tr("Contar como parede as cargas permanentes digitadas sobre vigas"));
    typed_->setObjectName("purchaseTypedWalls");
    typed_->setChecked(p.typedWalls);
    typed_->setToolTip(tr("Marque se você lançou o peso das paredes à mão, como carga distribuída. Reações de escadas ou de outras lajes não são parede."));
    form->insertRow(0, tr("Preços de referência"), region_);
    form->addRow(tr("Paredes sem tipo informado"), walls_);
    form->addRow(typed_);

    // Os materiais em uso primeiro.
    std::set<std::string> used;
    const auto takeoff = document->takeoff();
    for (const auto& item : takeoff.materials) used.insert(item.name), materials_.push_back(item.name);
    std::map<std::string, int> ids;
    std::vector<std::string> spare;
    for (const auto& [id, material] : m.materials()) {
        ids[material.name] = id;
        if (!used.count(material.name)) spare.push_back(material.name);
    }
    // Os outros concretos também, para comparar antes de escolher.
    std::set<std::string> ready;
    for (const auto& material : model::presetMaterials())
        if (model::looksConcrete(material) && !ids.count(material.name)) spare.push_back(material.name), ready.insert(material.name);
    // Treliças e enchimento das lajes, com a unidade em que se compram.
    std::map<std::string, std::string> supplies;
    for (const auto* list : {&takeoff.supplies, &takeoff.connections})
        for (const auto& item : *list)
            if (!used.count(item.name)) used.insert(item.name), materials_.push_back(item.name), supplies[item.name] = item.unit;
    // Fôrmas e alvenaria, por m²: entram na lista de materiais e custos. As alvenarias usadas primeiro.
    std::vector<std::string> areas(std::begin(concrete::kFormNames), std::end(concrete::kFormNames));
    for (const auto& [id, load] : m.loads())
        if (load.origin == model::LoadOrigin::Wall && !load.wall.name.empty() && !std::count(areas.begin(), areas.end(), load.wall.name))
            areas.push_back(load.wall.name);
    for (const auto& name : areas)
        if (!used.count(name)) used.insert(name), materials_.push_back(name), supplies[name] = "m²";
    for (int i = 0; i < walls_->count(); ++i) {
        const std::string name = concrete::masonryName(i);
        if (!used.count(name)) materials_.push_back(name), supplies[name] = "m²";
    }
    materials_.insert(materials_.end(), spare.begin(), spare.end());
    filling_ = true;
    materialTable_ = new QTableWidget(static_cast<int>(materials_.size()), 4);
    materialTable_->setObjectName("purchaseMaterials");
    materialTable_->setHorizontalHeaderLabels({tr("Material"), tr("Preço (R$)"), tr("Lançamento (R$/m³)"), tr("De onde vem")});
    for (int r = 0; r < materialTable_->rowCount(); ++r) {
        const auto& name = materials_[static_cast<std::size_t>(r)];
        const bool byVolume = !supplies.count(name) && (ready.count(name) || concrete::pricedByVolume(m, ids[name]));
        materialTable_->setItem(r, kName, fixedItem(QString::fromStdString(name) +
                                                    (supplies.count(name) ? tr(" — por ") + QString::fromStdString(supplies[name])
                                                     : byVolume ? tr(" — por m³") : tr(" — por kg")) +
                                                    (used.count(name) || supplies.count(name) ? QString() : tr(" (sem uso)"))));
        materialTable_->setItem(r, 1, new QTableWidgetItem);
        materialTable_->setItem(r, 2, byVolume ? new QTableWidgetItem : fixedItem(supplies.count(name) && supplies[name] == "m²" ? tr("incluído") : QString()));
        materialTable_->item(r, 2)->setData(Qt::UserRole, byVolume);
        materialTable_->setItem(r, 3, fixedItem({}));
    }

    // As bitolas em uso e as comerciais usuais, para dar para informar antes de detalhar.
    std::set<concrete::SteelKey> list{concrete::steelKey(0.005, 600)};
    for (double phi : {0.0063, 0.008, 0.010, 0.0125, 0.016, 0.020, 0.025, 0.032}) list.insert(concrete::steelKey(phi, 500));
    for (const auto& item : takeoff.steel) list.insert(concrete::steelKey(item.diameter, item.grade));
    for (const auto& [key, price] : p.steel) list.insert(key);
    steel_.assign(list.begin(), list.end());
    steelTable_ = new QTableWidget(static_cast<int>(steel_.size()), 5);
    steelTable_->setObjectName("purchaseSteel");
    steelTable_->setHorizontalHeaderLabels({tr("Aço"), tr("R$ por kg"), tr("R$ por barra"), tr("Montagem (R$/kg)"), tr("De onde vem")});
    for (int r = 0; r < steelTable_->rowCount(); ++r) {
        const auto& key = steel_[static_cast<std::size_t>(r)];
        steelTable_->setItem(r, kName, fixedItem(steelName(key.first / 1e4, key.second)));
        for (int c : {kPerKilo, kPerBar, kWork}) steelTable_->setItem(r, c, new QTableWidgetItem);
        steelTable_->setItem(r, kFrom, fixedItem({}));
    }
    filling_ = false;
    fill(p);
    connect(region_, &QComboBox::currentIndexChanged, this, [this] {
        concrete::Purchase now = document_->purchase();
        now.region = region_->property("shown").toString().toStdString();
        const bool good = collect(now);
        now.region = region_->currentData().toString().toStdString();
        if (good) fill(now);
    });
    for (auto* table : {materialTable_, steelTable_}) {
        table->verticalHeader()->hide();
        table->verticalHeader()->setDefaultSectionSize(24);
        table->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
        table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
        table->setSelectionMode(QAbstractItemView::SingleSelection);
        table->setEditTriggers(QAbstractItemView::AllEditTriggers);
    }
    connect(steelTable_, &QTableWidget::cellChanged, this, &PurchaseDialog::edited);
    connect(materialTable_, &QTableWidget::cellChanged, this, [this](int r, int c) { mark(materialTable_, r, c); });
    // A barra mais curta ou comprida muda o preço dela, não o do quilo.
    connect(stock_, &QLineEdit::editingFinished, this, [this] {
        for (int r = 0; r < steelTable_->rowCount(); ++r)
            if (!steelTable_->item(r, kPerKilo)->text().trimmed().isEmpty()) perBar(r);
    });

    auto* repeat = new QPushButton(tr("Repetir o primeiro preço por kg nas vazias"));
    repeat->setObjectName("purchaseRepeat");
    repeat->setAutoDefault(false);
    connect(repeat, &QPushButton::clicked, this, [this] { repeatSteel(); });
    status_ = new QLabel(tr("Em cinza, os preços de referência (o código é o da tabela SINAPI); em preto, os seus. Digite por cima para mudar e apague para voltar à referência. "
                            "Fôrma e alvenaria já incluem material e mão de obra. O que ficar em branco sai do custo, com aviso."));
    status_->setObjectName("purchaseStatus");
    status_->setWordWrap(true);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    buttons->setObjectName("purchaseButtons");
    buttons->button(QDialogButtonBox::Cancel)->setText(tr("Cancelar"));
    connect(buttons, &QDialogButtonBox::accepted, this, [this] {
        if (apply()) accept();
    });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    auto* layout = new QVBoxLayout(this);
    layout->addLayout(form);
    layout->addWidget(materialTable_, 1);
    layout->addWidget(steelTable_, 1);
    layout->addWidget(repeat, 0, Qt::AlignLeft);
    layout->addWidget(status_);
    layout->addWidget(buttons);
}

// Preços do projeto e, no que ele não tem, os da tabela, em cinza.
void PurchaseDialog::fill(const concrete::Purchase& p) {
    region_->setProperty("shown", QString::fromStdString(p.region));
    const auto& m = document_->model();
    filling_ = true;
    const auto put = [](QTableWidgetItem* item, const std::optional<double>& own, const std::optional<double>& table) {
        const QString reference = table ? price(*table) : QString();
        item->setData(kTable, reference);
        item->setText(own ? price(*own) : reference);
        item->setToolTip(table ? tr("Referência: R$ %1").arg(reference) : QString());
        item->setData(Qt::ForegroundRole, own || !table ? QVariant() : QVariant(QColor(125, 125, 125)));
    };
    const auto own = [](const auto& list, const auto& key) {
        const auto found = list.find(key);
        return found == list.end() ? std::nullopt : std::optional<double>(found->second);
    };
    for (int r = 0; r < materialTable_->rowCount(); ++r) {
        const auto& name = materials_[static_cast<std::size_t>(r)];
        const auto table = concrete::referenceFor(p.region, name, m);
        auto mine = own(p.materials, name);
        // O preço único de fôrma dos projetos antigos vale para todas.
        if (!mine && std::count(std::begin(concrete::kFormNames), std::end(concrete::kFormNames), name)) mine = own(p.materials, std::string(concrete::kFormName));
        const QString from = table ? QString::fromStdString(table->source) + (table->derived ? tr(", aproximado") : QString()) : QString();
        put(materialTable_->item(r, 1), mine, table ? std::optional(table->price) : std::nullopt);
        materialTable_->item(r, 3)->setText(from);
        if (materialTable_->item(r, 2)->data(Qt::UserRole).toBool()) put(materialTable_->item(r, 2), own(p.work, name), table ? table->work : std::nullopt);
    }
    for (int r = 0; r < steelTable_->rowCount(); ++r) {
        const auto& key = steel_[static_cast<std::size_t>(r)];
        const auto table = concrete::referenceSteel(p.region, key);
        steelTable_->item(r, kFrom)->setText(table ? QString::fromStdString(table->source) + (table->derived ? tr(", aproximado") : QString()) : QString());
        put(steelTable_->item(r, kPerKilo), own(p.steel, key), table ? std::optional(table->price) : std::nullopt);
        put(steelTable_->item(r, kWork), own(p.steelWork, key), table ? table->work : std::nullopt);
    }
    filling_ = false;
    for (int r = 0; r < steelTable_->rowCount(); ++r) perBar(r);
}

// Volta à referência o que se apaga e escurece o que se digita.
void PurchaseDialog::mark(QTableWidget* table, int row, int column) {
    if (filling_ || column == kName) return;
    auto* item = table->item(row, column);
    const QString reference = item->data(kTable).toString();
    filling_ = true;
    if (item->text().trimmed().isEmpty() && !reference.isEmpty()) item->setText(reference);
    item->setData(Qt::ForegroundRole, same(item->text(), reference) ? QVariant(QColor(125, 125, 125)) : QVariant());
    filling_ = false;
}

void PurchaseDialog::perBar(int row) {
    const auto stock = units::parseDecimal(stock_->text().toStdString());
    const double mass = stock.value_or(0) * concrete::barMass(steel_[static_cast<std::size_t>(row)].first / 1e4);
    const auto value = units::parseDecimal(steelTable_->item(row, kPerKilo)->text().trimmed().toStdString());
    filling_ = true;
    steelTable_->item(row, kPerBar)->setText(value && mass > 0 ? cents(*value * mass) : QString());
    steelTable_->item(row, kPerBar)->setData(Qt::ForegroundRole, steelTable_->item(row, kPerKilo)->data(Qt::ForegroundRole));
    filling_ = false;
}

// Quem compra por barra digita o preço dela; o do quilo acompanha, e vice-versa.
void PurchaseDialog::edited(int row, int column) {
    if (filling_ || column == kName) return;
    if (column == kPerBar) {
        const auto stock = units::parseDecimal(stock_->text().toStdString());
        const double mass = stock.value_or(0) * concrete::barMass(steel_[static_cast<std::size_t>(row)].first / 1e4);
        const QString text = steelTable_->item(row, kPerBar)->text().trimmed();
        const auto value = units::parseDecimal(text.toStdString());
        if (!text.isEmpty() && !(value && mass > 0)) return;
        filling_ = true;
        steelTable_->item(row, kPerKilo)->setText(text.isEmpty() ? QString() : price(std::round(*value / mass * 1e4) / 1e4));
        filling_ = false;
        mark(steelTable_, row, kPerKilo);
        if (text.isEmpty()) perBar(row);
        return;
    }
    mark(steelTable_, row, column);
    if (column == kPerKilo) perBar(row);
}

void PurchaseDialog::repeatSteel() {
    QString first;
    for (int r = 0; r < steelTable_->rowCount() && first.isEmpty(); ++r) first = steelTable_->item(r, kPerKilo)->text().trimmed();
    if (first.isEmpty()) {
        status_->setText(tr("Informe antes o preço de pelo menos uma bitola."));
        return;
    }
    for (int r = 0; r < steelTable_->rowCount(); ++r)
        if (steelTable_->item(r, kPerKilo)->text().trimmed().isEmpty()) steelTable_->item(r, kPerKilo)->setText(first);
}

bool PurchaseDialog::collect(concrete::Purchase& next) {
    const auto refuse = [this](const QString& text) {
        status_->setText("<b style='color:#c81e1e'>" + text.toHtmlEscaped() + "</b>");
        return false;
    };
    const auto stock = units::parseDecimal(stock_->text().toStdString());
    const auto useful = units::parseDecimal(useful_->text().toStdString()), profile = units::parseDecimal(profile_->text().toStdString());
    if (!stock || !useful || !profile) return refuse(tr("Confira os comprimentos: só números, com vírgula."));
    next.stock = *stock, next.profileStock = *profile, next.useful = *useful / 100;
    next.wallType = walls_->currentIndex(), next.typedWalls = typed_->isChecked();
    // O que está igual à referência não se grava: acompanha a tabela e o estado.
    const auto read = [&](const QTableWidgetItem* item, auto& list, const auto& key) {
        const QString text = item->text().trimmed();
        if (text.isEmpty() || same(text, item->data(kTable).toString())) {
            list.erase(key);
            return true;
        }
        const auto value = units::parseDecimal(text.toStdString());
        if (!value) return refuse(tr("\"%1\" não é um preço.").arg(text));
        list[key] = *value;
        return true;
    };
    for (int r = 0; r < materialTable_->rowCount(); ++r) {
        const auto& name = materials_[static_cast<std::size_t>(r)];
        if (!read(materialTable_->item(r, 1), next.materials, name)) return false;
        if (materialTable_->item(r, 2)->data(Qt::UserRole).toBool() && !read(materialTable_->item(r, 2), next.work, name)) return false;
    }
    next.materials.erase(concrete::kFormName);  // já está em cada fôrma
    for (int r = 0; r < steelTable_->rowCount(); ++r) {
        const auto& key = steel_[static_cast<std::size_t>(r)];
        if (!read(steelTable_->item(r, kPerKilo), next.steel, key) || !read(steelTable_->item(r, kWork), next.steelWork, key)) return false;
    }
    if (const auto wrong = concrete::checkPurchase(next); !wrong.empty()) return refuse(QString::fromStdString(wrong));
    return true;
}

bool PurchaseDialog::apply() {
    concrete::Purchase next = document_->purchase();
    next.region = region_->currentData().toString().toStdString();
    return collect(next) && document_->setPurchase(next);
}
}
