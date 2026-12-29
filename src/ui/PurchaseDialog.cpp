#include "ui/PurchaseDialog.h"

#include "core/concrete/Bill.h"
#include "core/concrete/Formulas.h"
#include "core/units/Number.h"
#include "ui/ResultsText.h"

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
enum { kName, kPerKilo, kPerBar };

QString plain(double value) { return QString::fromStdString(units::formatDecimal(value)); }
QString cents(double value) { return plain(std::round(value * 100) / 100); }

QTableWidgetItem* fixedItem(const QString& text) {
    auto* item = new QTableWidgetItem(text);
    item->setFlags(Qt::ItemIsEnabled);
    return item;
}
}

PurchaseDialog::PurchaseDialog(Document* document, QWidget* parent) : QDialog(parent), document_(document) {
    setObjectName("purchaseDialog");
    setWindowTitle(tr("Preços e barra comercial"));
    QSize size(560, 680);
    if (const auto* display = screen()) size = size.boundedTo(display->availableGeometry().size() - QSize(40, 60));
    resize(size);
    const auto& p = document->purchase();
    const auto& m = document->model();

    stock_ = new QLineEdit(plain(p.stock));
    stock_->setObjectName("purchaseStock");
    stock_->setToolTip(tr("Comprimento da barra reta que se compra. No Brasil, o vergalhão vem com 12 m."));
    useful_ = new QLineEdit(plain(std::round(p.useful * 1000) / 10));
    useful_->setObjectName("purchaseUseful");
    useful_->setToolTip(tr("Pontas deste tamanho para cima aparecem como sobra aproveitável; as menores, como perda."));
    auto* form = new QFormLayout;
    form->addRow(tr("Barra comercial (m)"), stock_);
    form->addRow(tr("Sobra aproveitável a partir de (cm)"), useful_);

    // Os materiais em uso primeiro.
    std::set<std::string> used;
    const auto takeoff = document->takeoff();
    for (const auto& item : takeoff.materials) used.insert(item.name), materials_.push_back(item.name);
    std::map<std::string, int> ids;
    for (const auto& [id, material] : m.materials()) {
        ids[material.name] = id;
        if (!used.count(material.name)) materials_.push_back(material.name);
    }
    // Treliças e enchimento das lajes, com a unidade em que se compram.
    std::map<std::string, std::string> supplies;
    for (const auto& item : takeoff.supplies)
        if (!used.count(item.name)) used.insert(item.name), materials_.push_back(item.name), supplies[item.name] = item.unit;
    // Fôrma e alvenaria, por m²: entram na lista de materiais e custos.
    std::vector<std::string> areas{concrete::kFormName};
    for (const auto& [id, load] : m.loads())
        if (load.origin == model::LoadOrigin::Wall && !load.wall.name.empty() && !std::count(areas.begin(), areas.end(), load.wall.name))
            areas.push_back(load.wall.name);
    for (const auto& name : areas)
        if (!used.count(name)) used.insert(name), materials_.push_back(name), supplies[name] = "m²";
    filling_ = true;
    materialTable_ = new QTableWidget(static_cast<int>(materials_.size()), 2);
    materialTable_->setObjectName("purchaseMaterials");
    materialTable_->setHorizontalHeaderLabels({tr("Material"), tr("Preço (R$)")});
    for (int r = 0; r < materialTable_->rowCount(); ++r) {
        const auto& name = materials_[static_cast<std::size_t>(r)];
        const auto price = p.materials.find(name);
        materialTable_->setItem(r, kName, fixedItem(QString::fromStdString(name) +
                                                    (supplies.count(name) ? tr(" — por ") + QString::fromStdString(supplies[name])
                                                     : concrete::pricedByVolume(m, ids[name]) ? tr(" — por m³") : tr(" — por kg")) +
                                                    (used.count(name) ? QString() : tr(" (sem uso)"))));
        materialTable_->setItem(r, 1, new QTableWidgetItem(price == p.materials.end() ? QString() : plain(price->second)));
    }

    // As bitolas em uso e as comerciais usuais, para dar para informar antes de detalhar.
    std::set<concrete::SteelKey> list{concrete::steelKey(0.005, 600)};
    for (double phi : {0.0063, 0.008, 0.010, 0.0125, 0.016, 0.020, 0.025}) list.insert(concrete::steelKey(phi, 500));
    for (const auto& item : takeoff.steel) list.insert(concrete::steelKey(item.diameter, item.grade));
    for (const auto& [key, price] : p.steel) list.insert(key);
    steel_.assign(list.begin(), list.end());
    steelTable_ = new QTableWidget(static_cast<int>(steel_.size()), 3);
    steelTable_->setObjectName("purchaseSteel");
    steelTable_->setHorizontalHeaderLabels({tr("Aço"), tr("R$ por kg"), tr("R$ por barra")});
    for (int r = 0; r < steelTable_->rowCount(); ++r) {
        const auto& key = steel_[static_cast<std::size_t>(r)];
        const auto price = p.steel.find(key);
        steelTable_->setItem(r, kName, fixedItem(steelName(key.first / 1e4, key.second)));
        steelTable_->setItem(r, kPerKilo, new QTableWidgetItem);
        steelTable_->setItem(r, kPerBar, new QTableWidgetItem);
        if (price != p.steel.end()) {
            steelTable_->item(r, kPerKilo)->setText(plain(std::round(price->second * 1e4) / 1e4));
            steelTable_->item(r, kPerBar)->setText(cents(price->second * p.stock * concrete::barMass(key.first / 1e4)));
        }
    }
    filling_ = false;
    for (auto* table : {materialTable_, steelTable_}) {
        table->verticalHeader()->hide();
        table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
        table->setSelectionMode(QAbstractItemView::SingleSelection);
        table->setEditTriggers(QAbstractItemView::AllEditTriggers);
    }
    connect(steelTable_, &QTableWidget::cellChanged, this, &PurchaseDialog::edited);
    // A barra mais curta ou comprida muda o preço dela, não o do quilo.
    connect(stock_, &QLineEdit::editingFinished, this, [this] {
        for (int r = 0; r < steelTable_->rowCount(); ++r)
            if (!steelTable_->item(r, kPerKilo)->text().trimmed().isEmpty()) edited(r, kPerKilo);
    });

    auto* repeat = new QPushButton(tr("Repetir o primeiro preço por kg nas vazias"));
    repeat->setObjectName("purchaseRepeat");
    repeat->setAutoDefault(false);
    connect(repeat, &QPushButton::clicked, this, [this] { repeatSteel(); });
    status_ = new QLabel(tr("Deixe em branco o que não souber: o custo sai sem esse item, com aviso. Os preços ficam gravados "
                            "no projeto."));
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
    layout->addWidget(materialTable_, 2);
    layout->addWidget(steelTable_, 3);
    layout->addWidget(repeat, 0, Qt::AlignLeft);
    layout->addWidget(status_);
    layout->addWidget(buttons);
}

// Quem compra por barra digita o preço dela; o do quilo acompanha, e vice-versa.
void PurchaseDialog::edited(int row, int column) {
    if (filling_ || column == kName) return;
    const auto stock = units::parseDecimal(stock_->text().toStdString());
    const double mass = stock.value_or(0) * concrete::barMass(steel_[static_cast<std::size_t>(row)].first / 1e4);
    const QString text = steelTable_->item(row, column)->text().trimmed();
    const auto value = units::parseDecimal(text.toStdString());
    const int other = column == kPerKilo ? kPerBar : kPerKilo;
    filling_ = true;
    if (text.isEmpty()) steelTable_->item(row, other)->setText({});
    else if (value && mass > 0)
        steelTable_->item(row, other)->setText(other == kPerBar ? cents(*value * mass)
                                                                : plain(std::round(*value / mass * 1e4) / 1e4));
    filling_ = false;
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

bool PurchaseDialog::apply() {
    concrete::Purchase next = document_->purchase();
    const auto refuse = [this](const QString& text) {
        status_->setText("<b style='color:#c81e1e'>" + text.toHtmlEscaped() + "</b>");
        return false;
    };
    const auto stock = units::parseDecimal(stock_->text().toStdString());
    const auto useful = units::parseDecimal(useful_->text().toStdString());
    if (!stock || !useful) return refuse(tr("Confira os comprimentos: só números, com vírgula."));
    next.stock = *stock, next.useful = *useful / 100;
    const auto read = [&](const QTableWidget* table, int row, int column, auto& list, const auto& key) {
        const QString text = table->item(row, column)->text().trimmed();
        if (text.isEmpty()) {
            list.erase(key);
            return true;
        }
        const auto value = units::parseDecimal(text.toStdString());
        if (!value) return refuse(tr("\"%1\" não é um preço.").arg(text));
        list[key] = *value;
        return true;
    };
    for (int r = 0; r < materialTable_->rowCount(); ++r)
        if (!read(materialTable_, r, 1, next.materials, materials_[static_cast<std::size_t>(r)])) return false;
    for (int r = 0; r < steelTable_->rowCount(); ++r)
        if (!read(steelTable_, r, kPerKilo, next.steel, steel_[static_cast<std::size_t>(r)])) return false;
    if (const auto wrong = concrete::checkPurchase(next); !wrong.empty()) return refuse(QString::fromStdString(wrong));
    return document_->setPurchase(next);
}
}
