#include "BuildInfo.h"
#include "audit/Audit.h"

#include <QApplication>
#include <QSysInfo>
#include <QTest>
#include <QWidget>
#include <gtest/gtest.h>

#include <cstdio>
#include <filesystem>
#include <string>

namespace fs = std::filesystem;
using viga::audit::Json;

// Grava em test_runs.jsonl cada teste cadastrado em test_catalog.json.
class AuditListener : public testing::EmptyTestEventListener {
public:
    explicit AuditListener(fs::path dir, std::string evidence)
        : dir_(std::move(dir)), evidence_(std::move(evidence)),
          catalog_(viga::audit::readJson(dir_ / "test_catalog.json")) {}

    void OnTestEnd(const testing::TestInfo& info) override {
        const std::string name = std::string(info.test_suite_name()) + "." + info.name();
        for (const auto& t : catalog_.at("tests")) {
            if (!t.contains("gtest") || !t.at("gtest").is_string() || t.at("gtest").get<std::string>() != name) continue;
            const auto& r = *info.result();
            viga::audit::Run run;
            run.timestamp = viga::audit::utcNow();
            run.testId = t.at("id");
            run.featureId = t.at("featureId");
            run.result = r.Skipped() ? "BLOCKED" : r.Passed() ? "PASS" : "FAIL";
            for (int i = 0; i < r.total_part_count(); ++i)
                if (r.GetTestPartResult(i).failed() || r.GetTestPartResult(i).skipped())
                    run.message += r.GetTestPartResult(i).summary();
            run.version = viga::build::kVersion;
            run.commit = viga::build::kCommit;
            run.dirty = viga::build::kDirty;
            run.environment = (QSysInfo::prettyProductName() + ", Qt " + qVersion()).toStdString();
            run.evidence = evidence_;
            viga::audit::appendRun(dir_ / "test_runs.jsonl", run);
            return;
        }
        std::fprintf(stderr, "[auditoria] teste sem cadastro: %s\n", name.c_str());
        uncatalogued_ = true;
    }
    bool uncatalogued() const { return uncatalogued_; }

private:
    fs::path dir_;
    std::string evidence_;
    Json catalog_;
    bool uncatalogued_ = false;
};

// Shift ou Ctrl simulados por um teste não podem continuar apertados no seguinte.
class KeysListener : public testing::EmptyTestEventListener {
    void OnTestStart(const testing::TestInfo&) override {
        if (QGuiApplication::keyboardModifiers() == Qt::NoModifier) return;
        QWidget nowhere;
        QTest::keyRelease(&nowhere, Qt::Key_Shift);
        if (QGuiApplication::keyboardModifiers() != Qt::NoModifier) std::fprintf(stderr, "[teclado] continua apertado\n");
    }
};

int main(int argc, char** argv) {
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM")) qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication app(argc, argv);
    testing::InitGoogleTest(&argc, argv);

    std::string auditDir, evidence;
    for (int i = 1; i + 1 < argc; ++i) {
        if (std::string(argv[i]) == "--audit-dir") auditDir = argv[i + 1];
        if (std::string(argv[i]) == "--evidence") evidence = argv[i + 1];
    }
    testing::UnitTest::GetInstance()->listeners().Append(new KeysListener);
    AuditListener* listener = nullptr;
    if (!auditDir.empty()) {
        listener = new AuditListener(auditDir, evidence);
        testing::UnitTest::GetInstance()->listeners().Append(listener);
        // O relatório de validação é gravado junto das evidências.
        qputenv("VIGA_REPORT_DIR", QByteArray::fromStdString(auditDir + "/evidence"));
    }
    int rc = RUN_ALL_TESTS();
    if (listener && listener->uncatalogued()) rc = 1;
    return rc;
}
