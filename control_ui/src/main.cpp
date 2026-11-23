#include "main_window.h"
#include "logindialog.h"
#include "op_logger.h"
#include <QApplication>

int main(int argc, char *argv[])
{
    //qDebug() << "1. program start";
#if defined(HAVE_WEBENGINE)
    // Qt WebEngine 硬性要求：必须在 QApplication 构造前设置共享 OpenGL 上下文
    QCoreApplication::setAttribute(Qt::AA_ShareOpenGLContexts);
#endif
    QApplication a(argc, argv);
    //qDebug() << "2. QApplication created";
    a.setWindowIcon(QIcon("./image/logo.png"));  // 从资源文件
    qRegisterMetaType<std::shared_ptr<Config::SystemConfig>>("std::shared_ptr<Config::SystemConfig>");
    qRegisterMetaType<std::shared_ptr<DeviceState>>("std::shared_ptr<DeviceState>");
    qRegisterMetaType<std::vector<int>>("std::vector<int>");
    qRegisterMetaType<nlohmann::ordered_json>("nlohmann::ordered_json");

    // 操作日志：./op_log/op_log.log（2MB 轮转，保留 10 份历史备份）
    OpLog::init();
    a.installEventFilter(new OpLogEventFilter(&a));
    OpLog::session(QStringLiteral("========== 程序启动 =========="));

    logindialog login;
    MainWindow w;

    // 登录成功 → 显示主界面（先 show 映射窗口，再 setUsername 设全屏，避免 WSL X server 焦点丢失）
    QObject::connect(&login, &logindialog::loginSuccess,
                     [&]() {
                         w.show();
                         w.setUsername(login.getUsername());
                     });

    // // 主界面请求切换用户 → 再显示登录框
    QObject::connect(&w, &MainWindow::switchUserRequest,
                     [&]() {
                         w.hide();
                         login.exec();
                     });
    // // 检查登录结果
    // qDebug() << "3. before login.exec()";
    login.show();
    //  if (login.exec() != QDialog::Accepted) {
    //      // 用户取消登录，直接退出程序
    //      return 0;
    //   }
    qDebug() << "4. login.exec() returned";
    int ret = a.exec();
    OpLog::session(QStringLiteral("========== 程序退出 =========="));
    return ret;
}
