#include "loginwidget.h"
#include "ui_loginwidget.h"
#include "dashwindow.h"
#include "protocol.h"
#include "themehelper.h"
#include <QIcon>
#include <QMessageBox>

LoginWidget::LoginWidget(QWidget *parent)
    : QWidget(parent)
    , ui(new Ui::LoginWidget)
{
    ui->setupUi(this);
    applyTheme(this);   // 跟另外两个程序统一暗黑主题
    setWindowTitle(QStringLiteral("GameClient 登录"));
    setWindowIcon(QIcon(QStringLiteral(":/images/app_icon.jpg")));
    socket = new QTcpSocket(this);
    ui->ipEdit->setText("127.0.0.1");
    ui->portEdit->setText(QString::number(GAME_PORT));
}

LoginWidget::~LoginWidget()
{
    delete ui;
}

void LoginWidget::on_loginBtn_clicked()
{
    socket->connectToHost(ui->ipEdit->text(), ui->portEdit->text().toUShort());
    if(!socket->waitForConnected(3000)){
        QMessageBox::warning(this, "连接失败", socket->errorString());
        return;
    }
    // 连接成功，弹出仪表盘，隐藏登录窗
    dash = new DashWindow(socket);
    dash->setAttribute(Qt::WA_DeleteOnClose);
    dash->show();
    this->hide();
}
