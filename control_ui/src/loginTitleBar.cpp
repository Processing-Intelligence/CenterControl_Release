#include "loginTitleBar.h"
#include <QMouseEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QWindow>
#include <QApplication>
#include <QDebug>

LoginTitleBar::LoginTitleBar(QWidget *parent)
    : QWidget(parent)
    , m_ignoreNextDblClick(false)
{
    setFixedHeight(60);
    setAttribute(Qt::WA_StyledBackground, true);
    setStyleSheet("background-color: rgba(10, 132, 255, 0.55);");

    // Logo
    logoLabel = new QLabel(this);
    logoLabel->setFixedSize(50, 50);
    logoLabel->setScaledContents(true);
    logoLabel->setPixmap(QPixmap(":/image/logo.png"));
    logoLabel->setStyleSheet("background-color: transparent;");

    // 标题
    titleLabel = new QLabel("用户登录", this);
    titleLabel->setStyleSheet(
        "background-color: transparent;"
        "color: rgba(10, 132, 255, 0.9);"
        "font-size: 20px;"
        "font-weight: bold;"
    );

    // 关闭按钮
    closeBtn = new QPushButton(this);
    closeBtn->setFixedSize(40, 40);

    QString closeBtnStyle =
        "QPushButton {"
        "    background-color: transparent;"
        "    background-repeat: no-repeat;"
        "    background-image: url(:/image/close.png);"
        "    background-position: center;"
        "    color: white;"
        "    font-size: 20px;"
        "    font-weight: bold;"
        "    border: none;"
        "}"
        "QPushButton:hover {"
        "    background-color: rgba(255, 0, 0, 0.7);"
        "    border-radius: 5px;"
        "}"
        "QPushButton:pressed {"
        "    background-color: rgba(255, 0, 0, 0.9);"
        "}";
    closeBtn->setStyleSheet(closeBtnStyle);

    // 中心部件（Logo + 标题）
    QWidget *centerWidget = new QWidget(this);
    centerWidget->setAttribute(Qt::WA_StyledBackground, true);
    centerWidget->setStyleSheet("background-color: transparent;");

    QHBoxLayout *centerLayout = new QHBoxLayout(centerWidget);
    centerLayout->setContentsMargins(0, 0, 0, 0);
    centerLayout->setSpacing(6);
    centerLayout->addWidget(logoLabel);
    centerLayout->addWidget(titleLabel);

    // 主布局
    QHBoxLayout *layout = new QHBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(centerWidget, 0, Qt::AlignCenter);
    layout->addWidget(closeBtn);
    setLayout(layout);

    // 安装事件过滤器并连接信号
    closeBtn->installEventFilter(this);
    connect(closeBtn, &QPushButton::clicked, this, &LoginTitleBar::handleCloseClicked);
}

void LoginTitleBar::handleCloseClicked()
{
    emit closeClicked();
}

void LoginTitleBar::setWindowTitle(const QString &title)
{
    titleLabel->setText(title);
}

void LoginTitleBar::setLogo(const QPixmap &pixmap)
{
    logoLabel->setPixmap(pixmap);
}

bool LoginTitleBar::eventFilter(QObject *watched, QEvent *event)
{
    // 处理关闭按钮的鼠标事件，防止传递到标题栏
    if (watched == closeBtn) {
        switch (event->type()) {
        case QEvent::MouseButtonPress:
        case QEvent::MouseButtonRelease:
        case QEvent::MouseButtonDblClick:
        case QEvent::MouseMove:
            return false; // 让按钮自己处理事件
        default:
            break;
        }
    }

    return QWidget::eventFilter(watched, event);
}

void LoginTitleBar::mousePressEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton) {
        return;
    }

    // 检查是否点击在关闭按钮上
    QWidget* child = childAt(event->pos());
    if (child == closeBtn) {
        return; // 是按钮，不处理拖动
    }

    // 启动窗口拖动
    if (window() && window()->windowHandle()) {
        window()->windowHandle()->startSystemMove();
    }
}

void LoginTitleBar::mouseDoubleClickEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton) {
        return;
    }

    // 检查是否双击在关闭按钮上
    QWidget* child = childAt(event->pos());
    if (child == closeBtn) {
        return;
    }

    // 检查是否在标题栏区域（除了按钮）
    if (titleLabel->geometry().contains(event->pos()) ||
        child == this ||
        child == logoLabel) {
    }
}
