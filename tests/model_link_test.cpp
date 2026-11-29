#include "model_link_test_support.h"

void ModelLinkTest::initTestCase() {
    QVERIFY(settingsDirectory_.isValid());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settingsDirectory_.path());
}

void ModelLinkTest::cleanup() {
    QSettings nativeSettings("AICraft", "Downloader");
    nativeSettings.remove("downloadTasks");
    nativeSettings.remove("darkTheme");
    nativeSettings.remove("chunkThreads");
    nativeSettings.remove("chunkThresholdMb");
    nativeSettings.remove("globalRequestLimit");
    nativeSettings.remove("downloadTable");
    nativeSettings.remove("fileConcurrency");
    nativeSettings.remove("downloadHostProfiles");
    nativeSettings.remove("downloadDirectory");
    nativeSettings.sync();
    QSettings settings(QSettings::IniFormat, QSettings::UserScope, "AICraft", "Downloader");
    settings.remove("downloadTasks");
    settings.remove("darkTheme");
    settings.remove("chunkThreads");
    settings.remove("chunkThresholdMb");
    settings.remove("globalRequestLimit");
    settings.remove("downloadTable");
    settings.remove("downloadHostProfiles");
    settings.sync();
}

QTEST_MAIN(ModelLinkTest)
#include "model_link_test.moc"
