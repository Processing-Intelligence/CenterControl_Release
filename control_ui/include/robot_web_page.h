/**
 * RobotWebPage —— 机器人点云 3D 网页入口页
 *
 * 设计要点：
 * 1) 页面只保留地址栏与「独立查看器」按钮，不再内嵌 QWebEngineView，
 *    点击后用独立 profile 的 Firefox 普通窗口打开平台页面（userChrome 隐藏浏览器工具栏、
 *    保留系统窗口按钮，可随时最小化切回本程序）（Ubuntu 22.04 工控机）；
 * 2) 默认地址 http://127.0.0.1:8021 指向本地点云平台，可用环境变量 STEEL_ROBOT_URL 覆盖；
 * 3) 同一 profile 只允许一个 Firefox 进程：启动前先查该 profile 是否已被占用，
 *    占用则复用现有窗口、不再拉起第二个进程，避免 “Firefox is already running” 对话框。
 */
#ifndef ROBOT_WEB_PAGE_H
#define ROBOT_WEB_PAGE_H

#include <QWidget>
#include <QString>

class QLineEdit;
class QLabel;
class QPushButton;

class RobotWebPage : public QWidget
{
    Q_OBJECT

public:
    explicit RobotWebPage(QWidget *parent = nullptr);
    ~RobotWebPage() override;

public slots:
    void setUrl(const QString &url);
    void reload();

private slots:
    void onLaunchViewerClicked();

private:
    void buildUi();
    QString defaultUrl() const;
    void loadUrl(const QString &url);

private:
    QLineEdit *m_url_edit = nullptr;
    QLabel *m_status_label = nullptr;
    QPushButton *m_viewer_button = nullptr;

    // 启动流程互斥：按钮双击 / 回车与点击同时触发时，只允许走一次启动，
    // 否则两个进程会同时去抢同一把 profile 锁。
    bool m_viewer_launching = false;
};

#endif // ROBOT_WEB_PAGE_H
