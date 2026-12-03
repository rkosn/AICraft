#include "mainwindow.h"
#include "../common/app_settings.h"
#include "../common/app_log.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDesktopServices>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QSettings>
#include <QSpinBox>
#include <QUrl>
#include <QVBoxLayout>
#include <QWidget>

QWidget *MainWindow::buildSettingsPage() {
 auto *settingsPage = new QWidget;
 settingsPage->setObjectName("settingsPage");
 auto *stl = new QVBoxLayout(settingsPage);
 stl->setContentsMargins(0, 4, 0, 12);
 stl->setSpacing(0);

 auto makeField = [](const QString &title, QWidget *control, const QString &hint = QString()) {
     auto *field = new QWidget;
     auto *layout = new QVBoxLayout(field);
     layout->setContentsMargins(0, 0, 0, 0);
     layout->setSpacing(6);
     auto *label = new QLabel(title);
     label->setObjectName("settingsFieldLabel");
     layout->addWidget(label);
     layout->addWidget(control);
     if (!hint.isEmpty()) {
         auto *description = new QLabel(hint);
         description->setObjectName("settingsHint");
         description->setWordWrap(true);
         layout->addWidget(description);
     }
     return field;
 };
 auto addSection = [stl](const QString &title, const QString &description, QWidget *panel) {
     auto *row = new QWidget;
     row->setObjectName("settingsSection");
     auto *layout = new QHBoxLayout(row);
     layout->setContentsMargins(0, 18, 0, 18);
     layout->setSpacing(24);
     auto *copy = new QWidget(row);
     copy->setObjectName("settingsSectionCopy");
     auto *copyLayout = new QVBoxLayout(copy);
     copyLayout->setContentsMargins(0, 2, 0, 0);
     copyLayout->setSpacing(8);
     auto *heading = new QLabel(title, copy);
     heading->setObjectName("settingsSectionTitle");
     auto *body = new QLabel(description, copy);
     body->setObjectName("settingsDescription");
     body->setWordWrap(true);
     copyLayout->addWidget(heading);
     copyLayout->addWidget(body);
     copyLayout->addStretch();
     layout->addWidget(copy, 1, Qt::AlignTop);
     panel->setObjectName("settingsPanel");
     panel->setAttribute(Qt::WA_StyledBackground);
     layout->addWidget(panel, 4);
     stl->addWidget(row);
     auto *separator = new QFrame;
     separator->setObjectName("settingsDivider");
     separator->setFrameShape(QFrame::HLine);
     separator->setFrameShadow(QFrame::Plain);
     separator->setFixedHeight(1);
     stl->addWidget(separator);
 };

 QSettings settings("AICraft", "Downloader");
 endpoint_ = new QComboBox;
 endpoint_->setObjectName("hfSource");
 endpoint_->addItem("Hugging Face 官网", "https://huggingface.co");
 endpoint_->addItem("hf-mirror.com", "https://hf-mirror.com");
 const int savedSource = endpoint_->findData(settings.value("hfEndpoint", "https://huggingface.co").toString());
 endpoint_->setCurrentIndex(savedSource < 0 ? 0 : savedSource);
 connect(endpoint_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int) {
     QSettings("AICraft", "Downloader").setValue("hfEndpoint", endpoint_->currentData().toString());
 });
 const QString configuredDownloadDirectory = settings.value("downloadDirectory").toString();
 const QString effectiveDirectory = effectiveDownloadDirectory(configuredDownloadDirectory);
 folder_ = new QLineEdit(effectiveDirectory);
 if (configuredDownloadDirectory.trimmed() != effectiveDirectory)
     saveDownloadDirectory(settings, effectiveDirectory);
 folder_->setObjectName("downloadDirectory");
 auto *browse = new QPushButton("选择目录");
 browse->setObjectName("chooseDownloadDirectory");
 browse->setFixedWidth(108);
 browse->setMinimumHeight(40);
 auto *directoryRow = new QHBoxLayout;
 directoryRow->setContentsMargins(0, 0, 0, 0);
 directoryRow->setSpacing(8);
 directoryRow->addWidget(folder_, 1);
 directoryRow->addWidget(browse);
 auto *locationPanel = new QWidget;
 auto *locationLayout = new QFormLayout(locationPanel);
 locationLayout->setContentsMargins(16, 16, 16, 16);
 locationLayout->setHorizontalSpacing(16);
 locationLayout->setVerticalSpacing(14);
 locationLayout->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
 locationLayout->addRow("默认保存目录", directoryRow);
 locationLayout->addRow("Hugging Face 下载源", endpoint_);
 addSection("文件保存与来源", "设置模型文件的默认位置，并选择 Hugging Face 官方站点或镜像。", locationPanel);

 comfyRoot_=new QLineEdit(settings.value("comfyUiRoot").toString()); comfyRoot_->setObjectName("comfyRootDirectory"); comfyRoot_->setPlaceholderText("选择 ComfyUI 根目录");
 auto *browseComfy=new QPushButton("浏览…"); browseComfy->setObjectName("chooseComfyDirectory");
 browseComfy->setFixedWidth(108); browseComfy->setMinimumHeight(40);
 auto *comfyRootRow=new QHBoxLayout; comfyRootRow->addWidget(comfyRoot_,1); comfyRootRow->addWidget(browseComfy);
 comfyPython_=new QLineEdit(settings.value("comfyPythonPath").toString()); comfyPython_->setObjectName("comfyPythonPath"); comfyPython_->setPlaceholderText("例如 ComfyUI\\python_embeded\\python.exe");
 auto *browsePython=new QPushButton("浏览…"); browsePython->setObjectName("chooseComfyPython");
 browsePython->setFixedWidth(108); browsePython->setMinimumHeight(40);
 auto *pythonRow=new QHBoxLayout; pythonRow->addWidget(comfyPython_,1); pythonRow->addWidget(browsePython);
 auto *comfyPanel=new QWidget; auto *comfyLayout=new QFormLayout(comfyPanel); comfyLayout->setContentsMargins(16,16,16,16); comfyLayout->setVerticalSpacing(14);
 comfyLayout->addRow("ComfyUI 目录",comfyRootRow); comfyLayout->addRow("ComfyUI Python",pythonRow);
 auto *autoInstallDependencies=new QCheckBox("安装插件后自动安装 requirements.txt 依赖"); autoInstallDependencies->setObjectName("autoInstallComfyDependencies"); autoInstallDependencies->setChecked(settings.value("autoInstallComfyDependencies",false).toBool()); comfyLayout->addRow("自动安装依赖",autoInstallDependencies);
 connect(autoInstallDependencies,&QCheckBox::toggled,this,[](bool enabled){QSettings("AICraft","Downloader").setValue("autoInstallComfyDependencies",enabled);});
 gitProxyEnabled_=new QCheckBox("Git 操作使用代理"); gitProxyEnabled_->setObjectName("gitProxyEnabled"); gitProxyEnabled_->setChecked(settings.value("gitProxyEnabled",false).toBool());
 gitProxyUrl_=new QLineEdit(settings.value("gitProxyUrl","http://127.0.0.1:7897").toString()); gitProxyUrl_->setObjectName("gitProxyUrl"); gitProxyUrl_->setPlaceholderText("http://127.0.0.1:7897");
 comfyLayout->addRow("Git 代理",gitProxyEnabled_); comfyLayout->addRow("代理地址",gitProxyUrl_); gitProxyUrl_->setEnabled(gitProxyEnabled_->isChecked());
 connect(gitProxyEnabled_,&QCheckBox::toggled,this,[this](bool enabled){gitProxyUrl_->setEnabled(enabled);QSettings("AICraft","Downloader").setValue("gitProxyEnabled",enabled);});
 connect(gitProxyUrl_,&QLineEdit::editingFinished,this,[this]{QSettings("AICraft","Downloader").setValue("gitProxyUrl",gitProxyUrl_->text().trimmed());});
 addSection("ComfyUI 环境", "配置 ComfyUI 安装目录和它使用的 Python，用于管理插件及安装插件依赖。",comfyPanel);
 connect(browseComfy,&QPushButton::clicked,this,[this]{const QString dir=QFileDialog::getExistingDirectory(this,"选择 ComfyUI 根目录",comfyRoot_->text());if(!dir.isEmpty()){comfyRoot_->setText(dir);QSettings("AICraft","Downloader").setValue("comfyUiRoot",dir);refreshComfyPlugins();}});
 connect(comfyRoot_,&QLineEdit::editingFinished,this,[this]{QSettings("AICraft","Downloader").setValue("comfyUiRoot",comfyRoot_->text().trimmed());refreshComfyPlugins();});
 connect(browsePython,&QPushButton::clicked,this,[this]{const QString file=QFileDialog::getOpenFileName(this,"选择 ComfyUI Python",comfyPython_->text(),"Python (python.exe)");if(!file.isEmpty()){comfyPython_->setText(file);QSettings("AICraft","Downloader").setValue("comfyPythonPath",file);}});
 connect(comfyPython_,&QLineEdit::editingFinished,this,[this]{QSettings("AICraft","Downloader").setValue("comfyPythonPath",comfyPython_->text().trimmed());});

 concurrency_ = new QSpinBox;
 concurrency_->setObjectName("fileConcurrency");
 concurrency_->setRange(1, 8);
 concurrency_->setValue(settings.value("fileConcurrency", 3).toInt());
 chunkThreads_ = new QSpinBox;
 chunkThreads_->setObjectName("chunkThreads");
 chunkThreads_->setRange(1, 8);
 chunkThreads_->setValue(qBound(1, settings.value("chunkThreads", 4).toInt(), 8));
 auto *transferPanel = new QWidget;
 auto *transferLayout = new QGridLayout(transferPanel);
 transferLayout->setContentsMargins(16, 16, 16, 16);
 transferLayout->setHorizontalSpacing(18);
 transferLayout->setVerticalSpacing(16);
 transferLayout->addWidget(makeField("同时下载文件数", concurrency_, "控制并行下载的文件数量。"), 0, 0);
 transferLayout->addWidget(makeField("单文件分块线程数", chunkThreads_, "仅对支持 Range 的大文件生效。"), 0, 1);
 auto *adaptiveInfo = new QLabel("文件达到 1 MB 后才启用分块；HTTP 请求数按处理器和并发文件数自动限制，超大文件最多使用 2 个分块。每个网络回复最多缓冲 256 KB。");
 adaptiveInfo->setObjectName("settingsHint");
 adaptiveInfo->setWordWrap(true);
 transferLayout->addWidget(adaptiveInfo, 1, 0, 1, 2);
 transferLayout->setColumnStretch(0, 1);
 transferLayout->setColumnStretch(1, 1);
 addSection("下载并发", "平衡下载速度与电脑响应。大文件可分块并行传输。", transferPanel);
 connect(chunkThreads_, qOverload<int>(&QSpinBox::valueChanged), this, [](int value) {
     QSettings("AICraft", "Downloader").setValue("chunkThreads", value);
 });

 token_ = new QLineEdit;
 token_->setObjectName("hfToken");
 token_->setEchoMode(QLineEdit::Password);
 token_->setPlaceholderText("粘贴访问令牌");
 civitaiKey_ = new QLineEdit;
 civitaiKey_->setObjectName("civitaiKey");
 civitaiKey_->setEchoMode(QLineEdit::Password);
 civitaiKey_->setPlaceholderText("粘贴 API Key");
 modelScopeToken_ = new QLineEdit;
 modelScopeToken_->setObjectName("modelScopeToken");
 modelScopeToken_->setEchoMode(QLineEdit::Password);
 modelScopeToken_->setPlaceholderText("粘贴 Access Token");
 auto *credentialPanel = new QWidget;
 auto *credentialLayout = new QGridLayout(credentialPanel);
 credentialLayout->setContentsMargins(16, 16, 16, 16);
 credentialLayout->setHorizontalSpacing(18);
 credentialLayout->setVerticalSpacing(14);
 credentialLayout->addWidget(makeField("Hugging Face Token", token_, "仅本次运行有效；访问私有仓库时填写。"), 0, 0);
 credentialLayout->addWidget(makeField("ModelScope Access Token", modelScopeToken_, "仅本次运行有效；访问受限仓库时填写。"), 0, 1);
 credentialLayout->addWidget(makeField("Civitai API Key", civitaiKey_, "访问受限模型时填写。"), 1, 0, 1, 2);
 credentialLayout->setColumnStretch(0, 1);
 credentialLayout->setColumnStretch(1, 1);
 addSection("访问凭据", "私有仓库或受限模型需要令牌时，在此临时提供。输入内容不会保存到设置中。", credentialPanel);
 connect(modelScopeToken_, &QLineEdit::textChanged, this, [this] { applyModelScopeToken(); });

 auto *appearancePanel = new QWidget;
 auto *appearanceLayout = new QVBoxLayout(appearancePanel);
 appearanceLayout->setContentsMargins(16, 14, 16, 14);
 appearanceLayout->setSpacing(12);
 auto *themeRow = new QHBoxLayout;
 auto *themeCopy = new QVBoxLayout;
 themeCopy->setSpacing(3);
 auto *themeLabel = new QLabel("颜色主题");
 themeLabel->setObjectName("settingsFieldLabel");
 auto *themeDescription = new QLabel("在浅色和深色界面之间切换");
 themeDescription->setObjectName("settingsHint");
 themeCopy->addWidget(themeLabel);
 themeCopy->addWidget(themeDescription);
 auto *theme = new QPushButton("切换浅色主题");
 theme->setObjectName("themeToggle");
 themeRow->addLayout(themeCopy, 1);
 themeRow->addWidget(theme);
 appearanceLayout->addLayout(themeRow);
 auto *logRow = new QHBoxLayout;
 logRow->setSpacing(12);
 auto *logPath = new QLabel("日志文件：" + appLogFilePath());
 logPath->setObjectName("logFilePath");
 logPath->setWordWrap(true);
 logRow->addWidget(logPath, 1);
 auto *openLog = new QPushButton("打开日志目录");
 openLog->setObjectName("openLogDirectory");
 logRow->addWidget(openLog);
 appearanceLayout->addLayout(logRow);
 addSection("界面与日志", "主题设置会保留；日志文件可用于排查下载和连接问题。", appearancePanel);
 connect(openLog, &QPushButton::clicked, this, [] {
     const QString path = appLogFilePath();
     if (!path.isEmpty()) QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(path).absolutePath()));
 });
 connect(theme, &QPushButton::clicked, this, [this, theme] {
     darkTheme_ = !darkTheme_;
     QSettings settings(QSettings::IniFormat, QSettings::UserScope, "AICraft", "Downloader");
     settings.setValue("darkTheme", darkTheme_);
     settings.sync();
     applyTheme();
     theme->setText(darkTheme_ ? "切换浅色主题" : "切换深色主题");
 });
 auto *settingsScroll = new QScrollArea;
 settingsScroll->setObjectName("settingsScroll");
 settingsScroll->setWidgetResizable(true);
 settingsScroll->setFrameShape(QFrame::NoFrame);
 settingsScroll->setWidget(settingsPage);

 connect(browse, &QPushButton::clicked, this, [this] {
     const QString directory = QFileDialog::getExistingDirectory(this, "选择保存目录", folder_->text());
     if (directory.isEmpty()) return;
     folder_->setText(directory);
     QSettings settings("AICraft", "Downloader");
     saveDownloadDirectory(settings, directory);
 });
 connect(folder_, &QLineEdit::textChanged, this, [](const QString &path) {
     QSettings settings("AICraft", "Downloader");
     saveDownloadDirectory(settings, path);
 });
 connect(concurrency_, qOverload<int>(&QSpinBox::valueChanged), this, [](int count) {
     QSettings("AICraft", "Downloader").setValue("fileConcurrency", count);
 });

 for (auto *field : {token_, civitaiKey_, modelScopeToken_, folder_}) field->setMinimumHeight(40);
 for (auto *field : {concurrency_, chunkThreads_}) field->setMinimumHeight(40);
 endpoint_->setMinimumHeight(40);
 theme->setMinimumHeight(40);
 QSettings uiSettings(QSettings::IniFormat, QSettings::UserScope, "AICraft", "Downloader");
 darkTheme_ = uiSettings.value("darkTheme", false).toBool();
 theme->setText(darkTheme_ ? "切换浅色主题" : "切换深色主题");

    return settingsScroll;
}
