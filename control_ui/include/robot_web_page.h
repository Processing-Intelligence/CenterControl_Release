/**
 * RobotWebPage —— 机器人点云 3D 网页入口页
 *
 * 设计要点：
 * 1) 页面只保留地址栏与「独立查看器」按钮，不再内嵌 QWebEngineView，
 *    点击后用系统/独立浏览器以无地址栏 app 窗口打开 robot.html；
 * 2) robot.html 内部存在相对路径 fetch('/api/filewatch/*') 与 sample-data.csv 等依赖，
 *    必须走 HTTP 加载，不能用 file://，因此默认地址指向本地点云服务；
 * 3) 现场可用环境变量 STEEL_ROBOT_URL 覆盖默认地址，不必改代码重编。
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
