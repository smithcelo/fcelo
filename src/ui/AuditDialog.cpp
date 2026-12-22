#include "ui/AuditDialog.h"

#include "audit/Audit.h"

#include <QCoreApplication>
#include <QDialogButtonBox>
#include <QDir>
#include <QHeaderView>
#include <QLabel>
#include <QTableWidget>
#include <QVBoxLayout>

#include <filesystem>

namespace viga::ui {
AuditDialog::AuditDialog(const QString& auditDir, QWidget* parent) : QDialog(parent) {
    setWindowTitle(tr("Estado da auditoria"));
    resize(820, 420);
    auto* layout = new QVBoxLayout(this);
    auto* summary = new QLabel;
    summary->setObjectName("auditSummary");
    summary->setWordWrap(true);
    auto* table = new QTableWidget(0, 4);
    table->setObjectName("auditTable");
    table->setHorizontalHeaderLabels({tr("ID"), tr("Funcionalidade"), tr("Estado"), tr("Última execução")});
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    table->verticalHeader()->hide();
    layout->addWidget(summary);
    layout->addWidget(table);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);

    try {
        const std::filesystem::path dir(auditDir.toStdU16String());
        const auto features = audit::readJson(dir / "feature_status.json");
        for (const auto& f : features.at("features")) {
            const int row = table->rowCount();
            table->insertRow(row);
            const auto last = f.value("lastRun", audit::Json(nullptr));
            const QStringList cells = {
                QString::fromStdString(f.at("id")), QString::fromStdString(f.at("name")),
                QString::fromStdString(f.at("status")),
                last.is_string() ? QString::fromStdString(last) : tr("nunca")};
            for (int c = 0; c < cells.size(); ++c) table->setItem(row, c, new QTableWidgetItem(cells[c]));
        }
        table->resizeColumnToContents(0);
        table->resizeColumnToContents(3);
        const auto problems = audit::verifyHistory(dir / "test_runs.jsonl");
        summary->setText(problems.empty()
            ? tr("Histórico de execuções íntegro. Pasta: %1").arg(QDir::toNativeSeparators(auditDir))
            : tr("ATENÇÃO: o histórico de execuções foi alterado (%1 problema(s)).").arg(problems.size()));
    } catch (const std::exception& e) {
        summary->setText(tr("Não foi possível ler a auditoria: %1").arg(QString::fromUtf8(e.what())));
    }
}
}
