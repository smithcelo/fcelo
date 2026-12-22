#pragma once
#include <QCoreApplication>
#include <QDialog>

namespace viga::ui {
// Consulta somente leitura de audit/feature_status.json.
class AuditDialog : public QDialog {
    Q_DECLARE_TR_FUNCTIONS(viga::ui::AuditDialog)
public:
    explicit AuditDialog(const QString& auditDir, QWidget* parent = nullptr);
};
}
