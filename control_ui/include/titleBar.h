#ifndef _TITLE_BAR_H_
#define _TITLE_BAR_H_

#include <QWidget>
#include <QTimer>

class QLabel;
class QPushButton;

class TitleBar : public QWidget
{
    Q_OBJECT

public:
    explicit TitleBar(QWidget *parent = nullptr);
    void setWindowTitle(const QString &title);
    void setLogo(const QPixmap &pixmap);
    void disableNormalButton(bool isDisabled);

signals:
    void minimizeClicked();
    void maximizeClicked();
    void closeClicked();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;

private slots:
    void handleMinimizeClicked();
    void handleMaximizeClicked();
    void handleCloseClicked();

private:
    QLabel *logoLabel;
    QLabel *titleLabel;
    QPushButton *minBtn;
    QPushButton *maxBtn;
    QPushButton *closeBtn;
    
    bool m_ignoreNextDblClick;  // 用于防止按钮点击后误触发双击
};

#endif // _TITLE_BAR_H_
