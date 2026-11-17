#include "titleBar.h"
#include <QMouseEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QWindow>
#include <QApplication>
#include <QDebug>

TitleBar::TitleBar(QWidget *parent) : QWidget(parent), m_ignoreNextDblClick(false)
{
    setFixedHeight(60);
    setAttribute(Qt::WA_StyledBackground, true);
    setStyleSheet("background-color: rgba(10, 132, 255, 0.55);");

    // Logo
    logoLabel = new QLabel(this);
    logoLabel->setFixedSize(50,50);
    logoLabel->setScaledContents(true);
    logoLabel->setPixmap(QPixmap(":/image/logo.png"));
    logoLabel->setStyleSheet("background-color: transparent;");

    // 标题
    titleLabel = new QLabel("表面处理工业智能体", this);
    titleLabel->setStyleSheet("background-color: transparent; color: rgba(10, 132, 255, 0.9); font-size: 20px; font-weight: bold;");

    // 按钮
    minBtn = new QPushButton(this);
    maxBtn = new QPushButton(this);
    closeBtn = new QPushButton(this);

    minBtn->setFixedSize(40,40);
    maxBtn->setFixedSize(40,40);
    closeBtn->setFixedSize(40,40);

    QString min_btn_tyle = "QPushButton {"
                       "    background-color: transparent;"
                       "    background-image: url(:/image/min.png);"
                       "    background-repeat: no-repeat;"
                       "    background-position: center;"
                       "    color: white;"
                       "    font-size: 20px;"
                       "    font-weight: bold;"
                       "    border: none;"
                       "}"
                       "QPushButton:hover {"
                       "    background-color: rgba(255, 255, 255, 0.1);"
                       "    border-radius: 5px;"
                       "}"
                       "QPushButton:pressed {"
                       "    background-color: rgba(255, 255, 255, 0.2);"
                       "}";
    
    QString max_btn_tyle = "QPushButton {"
                       "    background-color: transparent;"
                       "    background-image: url(:/image/max.png);"
                       "    background-repeat: no-repeat;"
                       "    background-position: center;"
                       "    color: white;"
                       "    font-size: 20px;"
                       "    font-weight: bold;"
                       "    border: none;"
                       "}"
                       "QPushButton:hover {"
                       "    background-color: rgba(255, 255, 255, 0.1);"
                       "    border-radius: 5px;"
                       "}";
    QString close_btn_tyle = "QPushButton {"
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
    minBtn->setStyleSheet(min_btn_tyle);
    maxBtn->setStyleSheet(max_btn_tyle);
    closeBtn->setStyleSheet(close_btn_tyle);

    QWidget *centerWidget = new QWidget(this);
    centerWidget->setAttribute(Qt::WA_StyledBackground, true);
    centerWidget->setStyleSheet("background-color: transparent;");
    QHBoxLayout *centerLayout = new QHBoxLayout(centerWidget);
    centerLayout->setContentsMargins(0, 0, 0, 0);
    centerLayout->setSpacing(6); // 调整 logo 和标题距离

    centerLayout->addWidget(logoLabel);
    centerLayout->addWidget(titleLabel);

    QHBoxLayout *layout = new QHBoxLayout(this);

    layout->addWidget(centerWidget, 0, Qt::AlignCenter); // 中间放 logo+标题
    layout->addWidget(minBtn);
    layout->addWidget(maxBtn);
    layout->addWidget(closeBtn);
    layout->setContentsMargins(5,0,5,0);
    setLayout(layout);


    // 为按钮安装事件过滤器
    minBtn->installEventFilter(this);
    maxBtn->installEventFilter(this);
    closeBtn->installEventFilter(this);

    // 信号连接 - 使用单独的函数来避免 lambda 的潜在问题
    connect(minBtn, &QPushButton::clicked, this, &TitleBar::handleMinimizeClicked);
    connect(maxBtn, &QPushButton::clicked, this, &TitleBar::handleMaximizeClicked);
    connect(closeBtn, &QPushButton::clicked, this, &TitleBar::handleCloseClicked);
}

// 按钮点击处理函数
void TitleBar::handleMinimizeClicked()
{
    emit minimizeClicked();
}

void TitleBar::handleMaximizeClicked()
{
    // 设置标志，防止双击事件处理
    m_ignoreNextDblClick = true;
    QTimer::singleShot(300, this, [this]() { 
        m_ignoreNextDblClick = false; 
    });
    emit maximizeClicked();
}

void TitleBar::handleCloseClicked()
{
    emit closeClicked();
}

void TitleBar::setWindowTitle(const QString &title)
{
    titleLabel->setText(title);
}

void TitleBar::setLogo(const QPixmap &pixmap)
{
    logoLabel->setPixmap(pixmap);
}

void TitleBar::disableNormalButton(bool isDisabled)
{
    minBtn->setDisabled(isDisabled);
    maxBtn->setDisabled(isDisabled);
}

// 事件过滤器 - 防止按钮事件传递到父控件
bool TitleBar::eventFilter(QObject *watched, QEvent *event)
{
    // 只处理按钮的鼠标事件
    if (watched == minBtn || watched == maxBtn || watched == closeBtn) {
        if (event->type() == QEvent::MouseButtonPress ||
            event->type() == QEvent::MouseButtonDblClick) {
            // 按钮的事件，不传递给父控件
            return false; // 返回 false 让按钮自己处理事件
        }
    }
    
    return QWidget::eventFilter(watched, event);
}

// 鼠标按下事件
void TitleBar::mousePressEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton)
        return;

    // 检查是否点击在按钮上
    QWidget* child = childAt(event->pos());
    if (child == minBtn || child == maxBtn || child == closeBtn) {
        // 是按钮，不处理拖动
        return;
    }

    
    // 启动窗口拖动
    if (window()->windowHandle()) {
        window()->windowHandle()->startSystemMove();
    }
}

// 鼠标双击事件
void TitleBar::mouseDoubleClickEvent(QMouseEvent *event)
{
    if (m_ignoreNextDblClick) {
        return;
    }

    // 检查是否双击在按钮上
    QWidget* child = childAt(event->pos());
    if (child == minBtn || child == maxBtn || child == closeBtn) {
        return;
    }

    // 检查是否在标题标签区域
    if (titleLabel->geometry().contains(event->pos()) || 
        child == this || 
        child == logoLabel) {
        emit maximizeClicked();
    }
}
