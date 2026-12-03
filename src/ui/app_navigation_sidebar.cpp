#include "app_navigation_sidebar.h"

#include <QButtonGroup>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>
#include <QColor>

namespace {
const QStringList pageTitles{
    "模型解析", "下载任务", "ComfyUI 插件", "设置"
};

const QStringList pageDescriptions{
    "粘贴链接，检查文件清单并确认下载。",
    "查看下载进度与任务状态。",
    "搜索、安装和管理 ComfyUI 自定义节点。",
    "配置凭据、来源和默认保存目录。"
};
}

AppNavigationSidebar::AppNavigationSidebar(QWidget *parent) : QWidget(parent) {
    setObjectName("sidebar");
    setFixedWidth(200);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(18, 24, 18, 18);
    layout->setSpacing(8);

    auto *brand = new QLabel("AICraft", this);
    brand->setObjectName("brand");
    layout->addWidget(brand);
    auto *subtitle = new QLabel("AI 模型下载器", this);
    subtitle->setObjectName("muted");
    layout->addWidget(subtitle);
    layout->addSpacing(24);

    auto *group = new QButtonGroup(this);
    group->setExclusive(true);
    for (int index = 0; index < pageTitles.size(); ++index) {
        auto *button = new QPushButton(pageTitles[index], this);
        button->setObjectName("nav");
        button->setCheckable(true);
        group->addButton(button, index);
        buttons_.append(button);
        layout->addWidget(button);
        connect(button, &QPushButton::clicked, this,
                [this, index] { emit navigationRequested(index); });
    }
    setCurrentPage(0);
    setDarkTheme(false);

    layout->addStretch();
    auto *footer = new QLabel("Windows · Qt 6", this);
    footer->setObjectName("muted");
    layout->addWidget(footer);
}

void AppNavigationSidebar::setDarkTheme(bool darkTheme) {
    const QString textColor = darkTheme ? "#ffffff" : "#000000";
    const QString hoverBackground = darkTheme ? "#294653" : "#dce8eb";
    const QString selectedBackground = darkTheme ? "#087e83" : "#d5efec";
    const QString accent = darkTheme ? "#51c5b0" : "#087e83";
    setStyleSheet(darkTheme ? "QWidget#sidebar{background:#101b22}"
                            : "QWidget#sidebar{background:#f1f4f5}");
    const QString style = QString(
        "QPushButton#nav{color:%1;background:transparent;border:0;text-align:left;padding:12px}"
        "QPushButton#nav:hover{color:%1;background:%2}"
        "QPushButton#nav:checked{color:%1;background:%3;border-left:3px solid %4;"
        "padding-left:9px;font-weight:600}").arg(textColor, hoverBackground, selectedBackground, accent);
    for (auto *button : buttons_) button->setStyleSheet(style);
    const QString labelStyle = QString("color:%1").arg(textColor);
    for (auto *label : findChildren<QLabel *>()) label->setStyleSheet(labelStyle);
}

void AppNavigationSidebar::setCurrentPage(int index) {
    if (index >= 0 && index < buttons_.size()) buttons_[index]->setChecked(true);
}

QString AppNavigationSidebar::pageTitle(int index) const {
    return pageTitles.value(index);
}

QString AppNavigationSidebar::pageDescription(int index) const {
    return pageDescriptions.value(index);
}
