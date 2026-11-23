/**
 * RobotWebPage —— 机器人点云 3D 网页视图（robot.html 内嵌页）
 *
 * 设计要点：
 * 1) 构建时若找到 Qt5 WebEngineWidgets，用 QWebEngineView 内嵌真实网页；
 * 2) 未找到（例如工控机没装 qtwebengine5-dev）则降级为提示 + 系统浏览器打开，
 *    保证 control_ui 在两种环境下都能编译通过，不影响现有页面；
 * 3) robot.html 内部存在相对路径 fetch('/api/filewatch/*') 与 sample-data.csv 等依赖，
 *    必须走 HTTP 加载，不能用 file://，因此默认地址指向本地点云服务。
 */
#ifndef ROBOT_WEB_PAGE_H
#define ROBOT_WEB_PAGE_H

#include <QWidget>
#include <QString>

class QLineEdit;
class QLabel;
class QPushButton;

#ifdef HAVE_WEBENGINE
class QWebEngineView;
#endif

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
    void onGoClicked();
    void onOpenExternalClicked();
    void onLaunchViewerClicked();

private:
    void buildUi();
    QString defaultUrl() const;
    void loadUrl(const QString &url);

private:
    QLineEdit *m_url_edit = nullptr;
    QLabel *m_status_label = nullptr;
#ifdef HAVE_WEBENGINE
    QWebEngineView *m_view = nullptr;
#else
    QLabel *m_placeholder = nullptr;
#endif
};

#endif // ROBOT_WEB_PAGE_H
