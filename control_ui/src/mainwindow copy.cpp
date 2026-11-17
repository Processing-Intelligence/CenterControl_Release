#include "mainwindow.h"
#include "ui_mainwindow.h"
#include <QMessageBox>
#include <QListWidgetItem>
#include <QThread>
#include <QObject>
#include <QFile>
#include <QTextStream>
#include <nlohmann/json.hpp>
#include <QDebug>
#include "taskworker.h"
#include "mainwindow copy.h"
#include "devicestate.h
MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent), ui(new Ui::MainWindow), quit_flag(false), isenable(true)
{
    ui->setupUi(this);
    this->initStyleSheet();
    // 2. 设置窗口背景为白色（防止黑色闪现）

    /*device=new CenterControl();
    if (!device->Init(1))
    {
        QMessageBox::warning(this, tr("系统配置初始化错误"), tr("请检查依赖文件"));
        exit(0);
    }*/
    device_worker = new DeviceWorker(this);
    device_thread = new QThread(this);
    device_worker->moveToThread(device_thread);
    connect(device_thread, &QThread::started, device_worker, &DeviceWorker::start);
    connect(this, &MainWindow::destroyed, device_worker, &DeviceWorker::stop);
    connect(device_worker, &DeviceWorker::sigDeviceState, this, &MainWindow::on_slot_device_state_update);
    connect(this, &MainWindow::sigDeviceConfigUpdated, device_worker, &DeviceWorker::onUpdateConfig);
    connect(device_worker, &DeviceWorker::sigConfigUpdated, this, &MainWindow::on_slot_update_config);
    device_thread->start();

    // 执行工艺
    initRunProcess();

    // 工件管理
    initToolMagazine();

    // 录入轨迹
    ui->lineEdit->setValidator(new QIntValidator(0, 10000000, this));

    // 编辑配置
    emit sigDeviceConfigUpdated();
    // 编辑工艺
    initEditProcess();
}

void MainWindow::initRunProcess()
{
    unit_name.append("工艺列表");
    unit_name.append("粗定位");
    unit_name.append("精定位");
    unit_name.append("变位机旋转");
    unit_name.append("打磨");
    unit_name.append("切割");
    unit_name.append("换刀");
    unit_name.append("刀具检测");
    unit_name.append("翻转工件");
    unit_name.append("退出工件");
    unit_name.append("测量/纠偏");
}

void MainWindow::initToolMagazine()
{
    std::vector<int> grind_tools;
    std::vector<int> cut_tools;
    device->GetGrindToolNum(grind_tools);
    device->GetCutToolNum(cut_tools);

    // 表格初始化
    ui->tooltablewidget->setColumnCount(6);
    ui->tooltablewidget->setHorizontalHeaderLabels(QStringList() << "列1" << "列2" << "列3" << "列4" << "列5" << "列6");
    // 列宽自适应
    ui->tooltablewidget->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    // 行距增大并且自适应
    ui->tooltablewidget->verticalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    // 共30个数据，6个一行，共5行
    for (int i = 0; i < cut_tools.size(); i++)
    {
        if (i % 6 == 0)
        {
            ui->tooltablewidget->insertRow(ui->tooltablewidget->rowCount());
        }
        QTableWidgetItem *item = new QTableWidgetItem(QString::number(cut_tools[i]));
        ui->tooltablewidget->setItem(i / 6, i % 6, item);
    }
    // 第六列开始为打磨刀具
    int start_col = cut_tools.size() / 6 + (cut_tools.size() % 6 == 0 ? 0 : 1);
    for (int i = 0; i < grind_tools.size(); i++)
    {
        if ((i + cut_tools.size()) % 6 == 0)
        {
            ui->tooltablewidget->insertRow(ui->tooltablewidget->rowCount());
        }
        QTableWidgetItem *item = new QTableWidgetItem(QString::number(grind_tools[i]));
        ui->tooltablewidget->setItem((i + cut_tools.size()) / 6, (i + cut_tools.size()) % 6, item);
    }
}


// 禁用 QWidget 及其所有子控件（递归遍历）
void MainWindow::disableAllChildWidgets(QWidget *parentWidget, bool disable)
{
    if (!parentWidget)
        return; // 防止空指针崩溃

    // 1. 禁用父控件本身（可选：若父控件是容器，可跳过，仅禁用子控件）
    // parentWidget->setEnabled(!disable);

    // 2. 递归遍历所有直接子对象
    QList<QObject *> childList = parentWidget->children();
    foreach (QObject *child, childList)
    {
        // 转换为 QWidget（只有 QWidget 及其子类有 setEnabled 方法）
        QWidget *childWidget = dynamic_cast<QWidget *>(child);
        if (childWidget)
        {
            childWidget->setEnabled(!disable);            // disable=true 时禁用（设为 false）
            disableAllChildWidgets(childWidget, disable); // 递归处理嵌套子控件
        }
    }
}

// 简化调用：启用所有控件（本质是调用上面的函数，disable=false）
void MainWindow::enableAllChildWidgets(QWidget *parentWidget)
{
    disableAllChildWidgets(parentWidget, false);
}

void MainWindow::on_switchUserButton_clicked()
{
    // 发出切换用户信号
    emit switchUserRequested();
    // 隐藏主窗口
    hide();
    quit_flag = false;
}

void MainWindow::setUsername(QString username)
{
    current_user = username;
    ui->currentUserLabel->setText(tr("当前用户: %1").arg(current_user));
    quit_flag = true;
    if (QString("操作员") == username)
    {
        isenable = true;
        disableAllChildWidgets(ui->recordtrajectorypage);
        disableAllChildWidgets(ui->editconfigpage);
        disableAllChildWidgets(ui->editprocesspage);
    }
    else
    {
        isenable = false;
        enableAllChildWidgets(ui->recordtrajectorypage);
        enableAllChildWidgets(ui->editconfigpage);
        enableAllChildWidgets(ui->editprocesspage);
    }
}

bool MainWindow::IsQuit()
{
    return quit_flag;
}

// 选项点击时切换页面
void MainWindow::onListWidgetItemClicked(QListWidgetItem *item)
{
    // 获取选项索引，切换到对应页面
    int index = ui->listWidget->row(item);
    ui->stackedWidget->setCurrentIndex(index);

    switch (index)
    {
    case 0: // 执行工艺
        // 获取运行状态

        break;
    case 1: // 刀库管理
        // 更新刀库

        break;
    case 2: // 查看日志
        // 更新日志
        ui->update_logo->click();
        break;
    case 3: // 录入轨迹

        break;
    case 4: // 编辑配置

        break;
    case 5: // 编辑工艺

        break;
    case 6: // 工件管理

        break;
    }
}

QWidget *MainWindow::createEditConfigPage()
{
    QWidget *page = new QWidget;
    QFormLayout *layout = new QFormLayout(page);

    layout->addRow("createEditConfigPage:", new QLineEdit);

    page->setLayout(layout);
    return page;
}

MainWindow::~MainWindow()
{
    device->SetCmd(1);
    usleep(500000);
    quit_flag = true;
    delete ui;
    delete timer;
    delete device;
}

void MainWindow::on_comboBox_currentIndexChanged(int index)
{
    if (1 == index || 8 == index || 9 == index)
    {
        ui->cmdparamedit->hide();
        ui->label_2->hide();
    }
    else
    {
        ui->cmdparamedit->show();
        ui->label_2->show();
    }
}

void MainWindow::on_cmd_start_clicked()
{
    if (0 != device->GetError())
    {
        QMessageBox::warning(this, tr("执行错误"), tr("设备有错误，不能运行"));
        return;
    }
    if (0xFF != device->GetRunState())
    {
        QMessageBox::warning(this, tr("执行错误"), tr("有任务在执行，不能运行"));
        return;
    }

    QString id = "";

    if (ui->cmdparamedit->isVisible())
    {
        bool ok;
        ui->cmdparamedit->text().toInt(&ok);
        if (!ok)
        {
            QMessageBox::warning(this, tr("执行参数错误"), tr("请输入整形数字"));
            return;
        }
    }

    device->SetCmd(0);

    TaskWorker *worker = new TaskWorker(device, id, ui->comboBox->currentIndex(), ui->cmdparamedit->text().toInt());
    QThread *thread = new QThread(this);
    worker->moveToThread(thread);
    connect(thread, &QThread::started, worker, &TaskWorker::run);
    connect(worker, &TaskWorker::finished, this, [=](int result)
            {
        QString res_str;
        if (0==result)
        {
            res_str="完成";
        }else if(1==result)
        {
            res_str="因停止中断";
            if (0==ui->comboBox->currentIndex())
            {
                res_str +=QString("于%1处").arg(device->GetProcessIndex());
            }
        }else
        {
            res_str="因异常中断";
            if (0==ui->comboBox->currentIndex())
            {
                res_str +=QString("于%1处").arg(device->GetProcessIndex());
            }
        }
        QMessageBox::information(this, tr("任务完成"), tr("任务结果：%1").arg(res_str));
        worker->deleteLater();
        thread->quit();
        thread->wait();
        thread->deleteLater(); });

    thread->start();
}

void MainWindow::on_cmd_stop_clicked()
{
    device->SetCmd(1);
}

void MainWindow::on_cmd_suspend_clicked()
{
    device->SetCmd(2);
}

void MainWindow::on_cmd_continue_clicked()
{
    if (2 == device->GetCmdState())
    {
        device->SetCmd(0);
    }
}

void MainWindow::run_task(void *arg)
{
    QThread *thread = static_cast<QThread *>(arg);
    QString id = "";
    int type = ui->comboBox->currentIndex();
    int param = ui->cmdparamedit->text().toInt();
    int ret = device->TaskRun(id.toStdString(), type, param);
    QString result;
    if (0 == ret)
    {
        result = unit_name[type] + ":完成";
    }
    else if (1 == ret)
    {
        result = unit_name[type] + ":因停止中断";
        if (0 == type)
        {
            result += QString("于%1处").arg(device->GetProcessIndex());
        }
    }
    else
    {
        result = unit_name[type] + ":因异常中断";
        if (0 == type)
        {
            result += QString("于%1处").arg(device->GetProcessIndex());
        }
    }
    thread->quit();
}

void MainWindow::on_tool_in_clicked()
{
    QTableWidgetItem *item = ui->tooltablewidget->currentItem();
    if (item)
    {
        int row = item->row();
        int column = item->column();
        int pos = column + 6 * row + 1;
        device->ReplenishTool(pos);
    }
}

void MainWindow::on_tool_out_clicked()
{
    QTableWidgetItem *item = ui->tooltablewidget->currentItem();
    if (item)
    {
        int row = item->row();
        int column = item->column();
        int pos = column + 6 * row + 1;
        device->ClearTool(pos);
    }
}


void MainWindow::on_SaveConfig_clicked()
{
    Config::SystemConfig *config = device->GetSystemConfig();
    config->config["ImageProcessing"]["ip"] = ui->I_ip->text().toStdString();
    config->config["ImageProcessing"]["port"] = ui->I_port->text().toInt();

    config->config["LineScanProcessing"]["ip"] = ui->L_ip->text().toStdString();

    config->config["PLC"]["ip"] = ui->P_ip->text().toStdString();
    config->config["PLC"]["rack"] = ui->P_rack->text().toInt();
    config->config["PLC"]["slot"] = ui->P_slot->text().toInt();

    config->config["Flexiv"]["ip"] = ui->F_ip->text().toStdString();
    config->config["Flexiv"]["port"] = ui->F_port->text().toInt();

    config->config["CoarseLocalization"]["CoarseAccuracy"] = ui->C_CoaresAcuracy->text().toDouble();
    config->config["CoarseLocalization"]["CoarseSearchCount"] = ui->C_CoarseSearchCount->text().toInt();
    config->config["CoarseLocalization"]["MapCoeff"] = ui->C_MapCoeff->text().toDouble();
    config->config["CoarseLocalization"]["MapCoeffInit"] = ui->C_MapCoeffInit->text().toDouble();

    config->config["PrecisionLocalization"]["PrecisionAccuracy3"] = ui->P_PrecisionAccuracy->text().toDouble();
    config->config["PrecisionLocalization"]["MapCoeff3"] = ui->P_MapCoeff->text().toDouble();
    config->config["PrecisionLocalization"]["MapCoeffInit3"] = ui->P_MapCoeffInit->text().toDouble();
    config->config["PrecisionLocalization"]["PrecisionAccuracy4"] = ui->P_PrecisionAccuracy2->text().toDouble();
    config->config["PrecisionLocalization"]["MapCoeff4"] = ui->P_MapCoeff2->text().toDouble();
    config->config["PrecisionLocalization"]["MapCoeffInit4"] = ui->P_MapCoeffInit2->text().toDouble();
    config->config["PrecisionLocalization"]["PrecisionAccuracy5"] = ui->P_PrecisionAccuracy3->text().toDouble();
    config->config["PrecisionLocalization"]["MapCoeff5"] = ui->P_MapCoeff3->text().toDouble();
    config->config["PrecisionLocalization"]["MapCoeffInit5"] = ui->P_MapCoeffInit3->text().toDouble();

    config->config["Capacity"]["Grind"] = ui->C_Grind->text().toDouble();
    config->config["Capacity"]["Cut"] = ui->C_Cut->text().toDouble();

    config->config["SafeLimit"]["Position"] = ui->S_Pos->text().toDouble();
    config->config["SafeLimit"]["Force"] = ui->S_Force->text().toDouble();

    config->config["TerminationCondition"]["Position"] = ui->T_Pos->text().toDouble();
    config->config["TerminationCondition"]["Force"] = ui->T_Force->text().toDouble();
    if (0 != config->SaveConfig())
    {
        QMessageBox::warning(this, tr("保存配置失败"), tr("配置文件写入失败"));
        return;
    }
    config->InitConfig();
}

void MainWindow::on_insertProcess_clicked()
{
    if (ui->processName->text().isEmpty())
    {
        QMessageBox::warning(this, tr("插入工艺失败"), tr("请输入工艺步名称"));
        return;
    }
    int row = ui->processTableWidget->rowCount();
    for (int i = 0; i < row; i++)
    {
        QTableWidgetItem *item = ui->processTableWidget->item(i, 0);
        if (item->text() == ui->processName->text())
        {
            QMessageBox::warning(this, tr("插入工艺失败"), tr("工艺步重名"));
            return;
        }
    }
    int currentRow = ui->processTableWidget->currentRow();
    int up_or_down = ui->processInsertPos->currentIndex(); // 0:up; 1:down
    int type = ui->processType->currentIndex() + 1;
    ui->processTableWidget->insertRow(currentRow + up_or_down);
    ui->processTableWidget->setItem(currentRow + up_or_down, 0, new QTableWidgetItem(ui->processName->text()));
    ui->processTableWidget->setItem(currentRow + up_or_down, 1, new QTableWidgetItem(QString::number(type)));
    QString data = "--";
    if (2 == type || 3 == type || 4 == type || 5 == type || 6 == type || 7 == type || 10 == type)
    {
        data = ui->processData->text();
    }
    ui->processTableWidget->setItem(currentRow + up_or_down, 2, new QTableWidgetItem(data));
    ui->processTableWidget->setItem(currentRow + up_or_down, 3, new QTableWidgetItem(unit_name[type]));

    nlohmann::ordered_json ProcessFlow;
    row = ui->processTableWidget->rowCount();
    for (int i = 0; i < row; i++)
    {
        std::string name_type;
        QTableWidgetItem *item0 = ui->processTableWidget->item(i, 0);
        if (item0)
            name_type = item0->text().toStdString();
        else
        {
            QMessageBox::warning(this, tr("插入工艺失败"), tr("item0 null"));
            return;
        }

        QTableWidgetItem *item1 = ui->processTableWidget->item(i, 1);
        int type = 0;
        if (item1)
            type = item1->text().toInt();
        else
        {
            QMessageBox::warning(this, tr("插入工艺失败"), tr("item1 null"));
            return;
        }
        ProcessFlow["ProcessFlow"][name_type]["type"] = type;

        if (2 == type || 3 == type || 4 == type || 5 == type || 6 == type || 7 == type || 10 == type)
        {
            QTableWidgetItem *item2 = ui->processTableWidget->item(i, 2);
            int data = 0;
            if (item2)
                data = item2->text().toInt();
            else
            {
                QMessageBox::warning(this, tr("插入工艺失败"), tr("item2 null"));
                return;
            }
            ProcessFlow["ProcessFlow"][name_type]["data"] = data;
        }
    }
    Config::SystemConfig *config = device->GetSystemConfig();
    if (0 != config->SaveProcess(ProcessFlow))
    {
        QMessageBox::warning(this, tr("插入工艺失败"), tr("工艺文件写入失败"));
        return;
    }
    config->InitProcess();
}

void MainWindow::on_deleteProcess_clicked()
{
    int currentRow = ui->processTableWidget->currentRow();
    if (currentRow < 0)
    {
        QMessageBox::warning(this, tr("删除工艺失败"), tr("未指定删除行"));
        return;
    }
    ui->processTableWidget->removeRow(currentRow);

    nlohmann::ordered_json ProcessFlow;
    int row = ui->processTableWidget->rowCount();
    for (int i = 0; i < row; i++)
    {
        std::string name_type;
        QTableWidgetItem *item0 = ui->processTableWidget->item(i, 0);
        if (item0)
            name_type = item0->text().toStdString();
        else
        {
            QMessageBox::warning(this, tr("插入工艺失败"), tr("item0 null"));
            return;
        }

        QTableWidgetItem *item1 = ui->processTableWidget->item(i, 1);
        int type = 0;
        if (item1)
            type = item1->text().toInt();
        else
        {
            QMessageBox::warning(this, tr("插入工艺失败"), tr("item1 null"));
            return;
        }
        ProcessFlow["ProcessFlow"][name_type]["type"] = type;

        if (2 == type || 3 == type || 4 == type || 5 == type || 6 == type || 7 == type || 10 == type)
        {
            QTableWidgetItem *item2 = ui->processTableWidget->item(i, 2);
            int data = 0;
            if (item2)
                data = item2->text().toInt();
            else
            {
                QMessageBox::warning(this, tr("插入工艺失败"), tr("item2 null"));
                return;
            }
            ProcessFlow["ProcessFlow"][name_type]["data"] = data;
        }
    }
    Config::SystemConfig *config = device->GetSystemConfig();
    if (0 != config->SaveProcess(ProcessFlow))
    {
        QMessageBox::warning(this, tr("插入工艺失败"), tr("工艺文件写入失败"));
        return;
    }
    config->InitProcess();
}

void MainWindow::on_update_logo_clicked()
{
    QString filename = "./log/CenterControl.log";
    QFile file(filename);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
    {
        QMessageBox::critical(this, "错误",
                              QString("无法打开文件：%1\n原因：%2").arg(filename).arg(file.errorString()));
        return;
    }
    QTextStream in(&file);
    in.setAutoDetectUnicode(true);
    QString fileContent = in.readAll();
    file.close();
    ui->looklogotextedit->setPlainText(fileContent);
}

void MainWindow::initStyleSheet()
{
    QFile file(":/qss/mainwindow.qss");
    if (file.open(QFile::ReadOnly))
    {
        QString styleSheet = QLatin1String(file.readAll());
        qApp->setStyleSheet(styleSheet);
        file.close();
    }
    else
    {
        qDebug() << "Failed to open style sheet file.";
    }

    QPalette palette;
    palette.setColor(QPalette::Window, Qt::white);
    this->setPalette(palette);
    this->setAutoFillBackground(true);
    this->setWindowFlags(Qt::FramelessWindowHint);

    device_worker = new DeviceWorker(this);
    device_thread = new QThread(this);

    connect(device_thread, &QThread::started, device_worker, &DeviceWorker::start);
    connect(this, &MainWindow::destroyed, device_worker, &DeviceWorker::stop);
    connect(device_worker, &DeviceWorker::sigDeviceState, this, &MainWindow::on_slot_device_state_update);

    device_worker->moveToThread(device_thread);
    device_thread->start();

    // 向左侧列表添加选项
    ui->listWidget->addItem("执行工艺");
    ui->listWidget->addItem("刀库管理");
    ui->listWidget->addItem("查看日志");
    ui->listWidget->addItem("录入轨迹");
    ui->listWidget->addItem("编辑配置");
    ui->listWidget->addItem("编辑工艺");
    ui->listWidget->addItem("电机管理");

    // 关联选项点击信号与页面切换槽函数
    connect(ui->listWidget, &QListWidget::itemClicked,
            this, &MainWindow::onListWidgetItemClicked);

    // 默认选中第一个选项
    ui->listWidget->setCurrentRow(0);
    current_user = "";
    page_index.storeRelaxed(0);
    state_name.append("运行");
    state_name.append("停止");
    state_name.append("暂停");
    state_name.append("异常停止");

    if (ui->titleBar)
    {
        disconnect(ui->titleBar, &TitleBar::minimizeClicked, 0, 0);
        disconnect(ui->titleBar, &TitleBar::maximizeClicked, 0, 0);
        disconnect(ui->titleBar, &TitleBar::closeClicked, 0, 0);
    }

    connect(ui->titleBar, &TitleBar::minimizeClicked, this, &MainWindow::on_titleBar_minimizeClicked);
    connect(ui->titleBar, &TitleBar::maximizeClicked, this, &MainWindow::on_titleBar_maximizeClicked);
    connect(ui->titleBar, &TitleBar::closeClicked, this, &MainWindow::on_titleBar_closeClicked);

    connect(ui->manual_pwm_begin, &QPushButton::clicked, this, &MainWindow::on_manual_pwm_begin_clicked);
    connect(ui->manual_pwm_end, &QPushButton::clicked, this, &MainWindow::on_manual_pwm_end_clicked);
    connect(ui->auto_pwm_set, &QPushButton::clicked, this, &MainWindow::on_auto_pwm_set_clicked);
}

void MainWindow::on_titleBar_minimizeClicked()
{
    this->showMinimized();
}

void MainWindow::on_titleBar_maximizeClicked()
{
    static bool isMaximized = false;
    if (isMaximized)
    {
        this->showNormal();
        isMaximized = false;
    }
    else
    {
        this->showMaximized();
        isMaximized = true;
    }
}

void MainWindow::on_titleBar_closeClicked()
{
    this->close();
}

void MainWindow::on_auto_pwm_set_clicked()
{
    int16_t pwm_value = ui->auto_pwm_value->text().toInt() * 10;
    device->SetAutoMotorPWM(pwm_value);
}

void MainWindow::on_manual_pwm_begin_clicked()
{
    int16_t pwm_value = ui->manual_pwm_value->text().toInt() * 10;
    device->WriteManualMotorPWM(pwm_value);
}

void MainWindow::on_manual_pwm_end_clicked()
{
    device->WriteManualMotorPWM(0);
}

void MainWindow::on_slot_device_state_update(const DeviceState &state)
{

    ui->liststatelabel->setText(QString("当期工艺步:%1").arg(state.m_process_index));
    if (0xFF != device->GetRunState())
    {
        ui->run_unit->setText(QString("当期执行单元:%1").arg(unit_name[state.m_run_state]));
    }
    else
    {
        ui->run_unit->setText(QString("当期执行单元:未执行"));
    }
    ui->run_state->setText(QString("当期执行状态:%1").arg(state_name[state.m_cmd_state]));
    ui->run_error->setText(QString("错误代码:%1").arg(state.m_error_code));

    if (state.m_motor_params.find("motor_voltage") != state.m_motor_params.end())
    {
        ui->voltage->setText(QString::number(state.m_motor_params["motor_voltage"]));
    }
    if (state.m_motor_params.find("motor_current") != state.m_motor_params.end())
    {
        ui->current->setText(QString::number(state.m_motor_params["motor_current"]));
    }
    if (state.m_motor_params.find("motor_accuracy") != state.m_motor_params.end())
    {
        ui->accuracy->setText(QString::number(state.m_motor_params["motor_accuracy"]));
    }
    if (state.m_motor_params.find("motor_pwm") != state.m_motor_params.end())
    {
        ui->pwm->setText(QString::number(state.m_motor_params["motor_pwm"]));
    }
    if (state.m_motor_params.find("motor_speed") != state.m_motor_params.end())
    {
        ui->speed->setText(QString::number(state.m_motor_params["motor_speed"]));
    }
    if (state.m_motor_params.find("motor_temperature") != state.m_motor_params.end())
    {
        ui->temperature->setText(QString::number(state.m_motor_params["motor_temperature"]));
    }
}

void MainWindow::on_slot_update_config(const Config::SystemConfig &config)
{
    ui->I_ip->setText(QString::fromStdString(config->config["ImageProcessing"]["ip"]));
    ui->I_port->setText(QString::number(config->config["ImageProcessing"]["port"].get<int32_t>()));
    ui->L_ip->setText(QString::fromStdString(config->config["LineScanProcessing"]["ip"]));

    ui->P_ip->setText(QString::fromStdString(config->config["PLC"]["ip"]));
    ui->P_rack->setText(QString::number(config->config["PLC"]["rack"].get<int32_t>()));
    ui->P_slot->setText(QString::number(config->config["PLC"]["slot"].get<int32_t>()));

    ui->F_ip->setText(QString::fromStdString(config->config["Flexiv"]["ip"]));
    ui->F_port->setText(QString::number(config->config["Flexiv"]["port"].get<int32_t>()));

    ui->C_CoaresAcuracy->setText(QString::number(config->config["CoarseLocalization"]["CoarseAccuracy"].get<double>()));
    ui->C_CoarseSearchCount->setText(QString::number(config->config["CoarseLocalization"]["CoarseSearchCount"].get<int32_t>()));
    ui->C_MapCoeff->setText(QString::number(config->config["CoarseLocalization"]["MapCoeff"].get<double>()));
    ui->C_MapCoeffInit->setText(QString::number(config->config["CoarseLocalization"]["MapCoeffInit"].get<double>()));

    ui->P_PrecisionAccuracy->setText(QString::number(config->config["PrecisionLocalization"]["PrecisionAccuracy3"].get<double>()));
    ui->P_MapCoeff->setText(QString::number(config->config["PrecisionLocalization"]["MapCoeff3"].get<double>()));
    ui->P_MapCoeffInit->setText(QString::number(config->config["PrecisionLocalization"]["MapCoeffInit3"].get<double>()));
    ui->P_PrecisionAccuracy2->setText(QString::number(config->config["PrecisionLocalization"]["PrecisionAccuracy4"].get<double>()));
    ui->P_MapCoeff2->setText(QString::number(config->config["PrecisionLocalization"]["MapCoeff4"].get<double>()));
    ui->P_MapCoeffInit2->setText(QString::number(config->config["PrecisionLocalization"]["MapCoeffInit4"].get<double>()));
    ui->P_PrecisionAccuracy3->setText(QString::number(config->config["PrecisionLocalization"]["PrecisionAccuracy5"].get<double>()));
    ui->P_MapCoeff3->setText(QString::number(config->config["PrecisionLocalization"]["MapCoeff5"].get<double>()));
    ui->P_MapCoeffInit3->setText(QString::number(config->config["PrecisionLocalization"]["MapCoeffInit5"].get<double>()));

    ui->C_Grind->setText(QString::number(config->config["Capacity"]["Grind"].get<double>()));
    ui->C_Cut->setText(QString::number(config->config["Capacity"]["Cut"].get<double>()));

    ui->S_Pos->setText(QString::number(config->config["SafeLimit"]["Position"].get<double>()));
    ui->S_Force->setText(QString::number(config->config["SafeLimit"]["Force"].get<double>()));

    ui->T_Pos->setText(QString::number(config->config["TerminationCondition"]["Position"].get<double>()));
    ui->T_Force->setText(QString::number(config->config["TerminationCondition"]["Force"].get<double>()));
    // 列宽自适应
    ui->processTableWidget->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    ui->processTableWidget->setColumnCount(4);
    ui->processTableWidget->setHorizontalHeaderLabels(QStringList() << "工艺步名称" << "单元类型" << "单元数据" << "单元名称");
    ui->processData->setValidator(new QIntValidator(0, 10000000, this));
    Config::SystemConfig *config = device->GetSystemConfig();
    uint32_t process_index = 0;
    for (process_index = 0; process_index < config->process_flow_elements.size(); process_index++)
    {

        int row = ui->processTableWidget->rowCount(); // 当前表格行数
        ui->processTableWidget->insertRow(row);       // 新增一行

        ui->processTableWidget->setItem(row, 0, new QTableWidgetItem(QString::fromStdString(config->process_flow_elements[process_index])));
        ui->processTableWidget->setItem(row, 1, new QTableWidgetItem(QString::number(config->process["ProcessFlow"][config->process_flow_elements[process_index]]["type"].get<int32_t>())));
        int type = config->process["ProcessFlow"][config->process_flow_elements[process_index]]["type"].get<int32_t>();
        QString data = "--";
        if (2 == type || 3 == type || 4 == type || 5 == type || 6 == type || 7 == type || 10 == type)
        {
            data = QString::number(config->process["ProcessFlow"][config->process_flow_elements[process_index]]["data"].get<int32_t>());
        }
        ui->processTableWidget->setItem(row, 2, new QTableWidgetItem(data));
        ui->processTableWidget->setItem(row, 3, new QTableWidgetItem(unit_name[type]));
    }
}