#pragma once

#include <QWidget>
#include <QString>
#include <QVector>

class QPushButton;
class AppNavigationSidebar final : public QWidget {
    Q_OBJECT
public:
    explicit AppNavigationSidebar(QWidget *parent = nullptr);

    void setCurrentPage(int index);
    void setDarkTheme(bool darkTheme);
    QString pageTitle(int index) const;
    QString pageDescription(int index) const;

signals:
    void navigationRequested(int index);

private:
    QVector<QPushButton *> buttons_;
};
