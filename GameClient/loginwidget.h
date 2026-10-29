#ifndef LOGINWIDGET_H
#define LOGINWIDGET_H

#include <QWidget>
#include <QTcpSocket>
namespace Ui {
class LoginWidget;
}
class DashWindow;
class LoginWidget : public QWidget
{
    Q_OBJECT

public:
    explicit LoginWidget(QWidget *parent = nullptr);
    ~LoginWidget();

private slots:
    void on_loginBtn_clicked();

private:
    Ui::LoginWidget *ui;
    QTcpSocket* socket;
    DashWindow* dash=nullptr;
};

#endif // LOGINWIDGET_H
