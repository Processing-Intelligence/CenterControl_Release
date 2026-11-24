/**
 * RobotWebPage —— 机器人点云 3D 网页入口页
 *
 * 设计要点：
 * 1) 页面只保留地址栏与「独立查看器」按钮，不再内嵌 QWebEngineView，
 *    点击后用独立 profile 的 Firefox 普通窗口打开平台页面（userChrome 隐藏浏览器工具栏、
 *    保留系统窗口按钮，可随时最小化切回本程序）（Ubuntu 22.04 工控机）；
 * 2) 默认地址 http://127.0.0.1:8021 指向本地点云平台，可用环境变量 STEEL_ROBOT_URL 覆盖。
 */
#ifndef ROBOT_WEB_PAGE_H
#define ROBOT_WEB_PAGE_H

#include <QWidget>
#include <QString>

class QLineEdit;
class QLabel;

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
};

#endif // ROBOT_WEB_PAGE_H
