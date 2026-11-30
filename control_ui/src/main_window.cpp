
#include "main_window.h"
#include "ui_main_window.h"
#include "op_logger.h"
#include "laser_profile_page.h"
#include "pointcloud_page.h"
#include "robot_web_page.h"
#include <QMessageBox>
#include <QFile>
#include <QThread>
#include <QVBoxLayout>
#include <QDialog>
#include <QComboBox>
#include <QTableWidget>
#include <QHeaderView>
#include <QDialogButtonBox>
#include <QTreeWidget>
#include <unistd.h>

// 配置组英文 key → 中文名（没有映射的组直接显示英文 key）
static QMap<QString, QString> kGroupCn() {
    return {
        {"ImageProcessing", "图像处理"},
        {"LineScanProcessing", "线扫"},
        {"PLC", "PLC"},
        {"Flexiv", "非夕"},
        {"CoarseLocalization", "粗定位设置"},
        {"PrecisionLocalization", "精定位设置"},
        {"Capacity", "容量"},
        {"SafeLimit", "安全限制"},
        {"TerminationCondition", "终止条件"},
    };
}

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent), ui(new Ui::MainWindow)
{
    ui->setupUi(this);
    initUI();

    // 创建设备工作线程并连接信号，保证后续的 emit 有接收者
    m_device_worker = new DeviceWorker();
    m_device_thread = new QThread();
    connect(m_device_thread, &QThread::started, m_device_worker, &DeviceWorker::start);
    // 线程清理在 ~MainWindow 里 quit()+wait() 后显式 delete，不再用 finished→deleteLater，
    // 否则 wait() 返回后 finished 已 emit，deleteLater 和显式 delete 会双重释放。
    connect(m_device_worker, &DeviceWorker::sigDeviceStateUpdated, this, &MainWindow::onDeviceStateUpdated);
    connect(m_device_worker, &DeviceWorker::sigDeviceConfigUpdated, this, &MainWindow::onDeviceConfigUpdated);
    connect(m_device_worker, &DeviceWorker::sigToolMagazineUpdated, this, &MainWindow::onToolMagazineUpdated);
    connect(m_device_worker, &DeviceWorker::sigTaskfinished, this, &MainWindow::onTaskFinished);
    connect(this, &MainWindow::startTask, m_device_worker, &DeviceWorker::task_run);
    connect(this, &MainWindow::stopTask, m_device_worker, &DeviceWorker::task_stop);
    connect(this, &MainWindow::suspendTask, m_device_worker, &DeviceWorker::task_suspend);
    connect(this, &MainWindow::resumeTask, m_device_worker, &DeviceWorker::task_resume);
    connect(this, &MainWindow::upDateDeviceConfigRequest, m_device_worker, &DeviceWorker::onUpdateConfig);
    connect(this, &MainWindow::upDateToolMagazineRequest, m_device_worker, &DeviceWorker::onUpdateToolMagazine);
    connect(this, &MainWindow::replishedTool, m_device_worker, &DeviceWorker::onReplishTool);
    connect(this, &MainWindow::clearedTool, m_device_worker, &DeviceWorker::onClearTool);
    connect(this, &MainWindow::insertProcessRequest, m_device_worker, &DeviceWorker::onInsetProcess);
    connect(this, &MainWindow::deleteProcessRequest, m_device_worker, &DeviceWorker::onDeleteProcess);
    connect(this, &MainWindow::saveConfigRequest, m_device_worker, &DeviceWorker::onSaveConfig);
    connect(this, &MainWindow::setManualPwmSet, m_device_worker, &DeviceWorker::onSetManualPwmSet);
    connect(this, &MainWindow::setAutoPwmSet, m_device_worker, &DeviceWorker::onSetAutoPwmSet);
    connect(this, &MainWindow::stopManualPwmSet, m_device_worker, &DeviceWorker::onStopManualPwmSet);
    m_read_timer = new QTimer(this);
    m_read_timer->setInterval(1000);
    connect(m_read_timer, &QTimer::timeout, m_device_worker, &DeviceWorker::onReadTimeOut, Qt::DirectConnection);
    m_read_timer->start();
    m_device_worker->moveToThread(m_device_thread);
    m_device_thread->start();

    // 请求初始化数据（在 worker 已创建并连接后发出）
    initAllDataModels();
    initEditProcess();
    initConfigTree();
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

void MainWindow::setUsername(QString username)
{
    current_user = username;
    ui->currentUserLabel->setText(tr("当前用户: %1").arg(current_user));
    OpLog::setUser(username);
    OpLog::action(QStringLiteral("[登录] 用户=%1").arg(username));
    if (QString("操作员") == username)
    {
        ui->titleBar->disableNormalButton(true);
        this->showFullScreen();
        ui->listWidget->item(2)->setHidden(true);
        ui->listWidget->item(3)->setHidden(true);
        ui->listWidget->item(4)->setHidden(true);
        disableAllChildWidgets(ui->recordtrajectorypage);
        disableAllChildWidgets(ui->editconfigpage);
        disableAllChildWidgets(ui->editprocesspage);
        // 按钮权限由拉取/新增/删除各自的 enable 状态控制
    }
    else
    {
        ui->titleBar->disableNormalButton(false);
        this->showNormal();
        ui->listWidget->item(2)->setHidden(false);
        ui->listWidget->item(3)->setHidden(false);
        ui->listWidget->item(4)->setHidden(false);
        ui->process_set_widget->setHidden(false);
        ui->motor_set_widget->setHidden(false);
        enableAllChildWidgets(ui->recordtrajectorypage);
        enableAllChildWidgets(ui->editconfigpage);
        enableAllChildWidgets(ui->editprocesspage);
    }
}

void MainWindow::onListWidgetItemClicked(QListWidgetItem *item)
{
    // 获取选项索引，切换到对应页面
    int index = ui->listWidget->row(item);
    ui->stackedWidget->setCurrentIndex(index);
    if (item)
        OpLog::action(QStringLiteral("[页面] 切换到 %1").arg(item->text()));

    switch (index)
    {
    case 2: // 查看日志
        // 更新日志
        ui->update_logo->click();
        break;
    case 3: // 录入轨迹
        break;
    case 4: // 编辑配置
        break;
    case 5: // 编辑工艺
        initEditProcess();
        break;
    case 6: // 工件管理
        break;
    case 7: // 线扫轮廓
        if (m_laser_page)
            m_laser_page->reload();
        break;
    case 8: // 点云
        if (m_pointcloud_page)
            m_pointcloud_page->reload();
        break;
    case 9: // 工艺配方
        loadRecipeLibrary();
        break;
    }
}

void MainWindow::refreshViewerPages()
{
    if (m_laser_page)
        m_laser_page->reload();
    if (m_pointcloud_page)
        m_pointcloud_page->reload();
}
void MainWindow::on_titleBar_minimizeClicked()
{
    this->showMinimized();
}

void MainWindow::on_titleBar_maximizeClicked()
{
    if (this->isFullScreen())
    {
        this->showNormal();
    }
    else
    {
        this->showFullScreen();
    }
}
void MainWindow::on_titleBar_closeClicked()
{
    this->close();
}


MainWindow::~MainWindow()
{
    // 尽量优雅地停止设备并清理工作线程
    usleep(500000);

    if (m_device_worker)
    {
        QMetaObject::invokeMethod(m_device_worker, "stop", Qt::QueuedConnection);
    }
    if (m_device_thread)
    {
        m_device_thread->quit();
        m_device_thread->wait();
    }

    delete m_device_worker;
    m_device_worker = nullptr;
    delete m_device_thread;
    m_device_thread = nullptr;

    delete ui;
}

void MainWindow::on_comboBox_currentIndexChanged(int index)
{
    // 翻转工件(8)、退出工件(9)不需要执行参数；其余（含粗定位1）都显示参数输入框，startTask 时随 type 一起传
    if (8 == index || 9 == index)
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
    int type = ui->comboBox->currentIndex();
    int param = ui->cmdparamedit->text().toInt();
    if(m_device_state == nullptr){
        QMessageBox::warning(this, tr("连接错误"), tr("设备未连接，不能运行"));
        return;
    }
    if (0 != m_device_state->m_error)
    {
        QMessageBox::warning(this, tr("执行错误"), tr("设备有错误，不能运行"));
        return;
    }
    if (0xFF != m_device_state->m_run_state)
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
    // 记录本轮日志起点：打磨终止量只认这次运行之后打印的那行
    if (m_laser_page)
        m_laser_page->noteTaskStart();

    OpLog::action(QStringLiteral("[指令] 开始执行 工艺=%1 起始步=%2")
                      .arg(ui->comboBox->currentText())
                      .arg(ui->cmdparamedit->text()));
    emit startTask(type, param);
}

void MainWindow::on_cmd_stop_clicked()
{
    OpLog::action(QStringLiteral("[指令] 停止"));
    emit stopTask();
}

void MainWindow::on_cmd_suspend_clicked()
{
    OpLog::action(QStringLiteral("[指令] 暂停"));
    emit suspendTask();
}

void MainWindow::on_cmd_continue_clicked()
{
    OpLog::action(QStringLiteral("[指令] 继续"));
    emit resumeTask();
}

void MainWindow::on_tool_in_clicked()
{
    QTableWidgetItem *item = ui->tooltablewidget->currentItem();
    if (item)
    {
        int row = item->row();
        int column = item->column();
        int pos = column + 6 * row + 1;
        OpLog::action(QStringLiteral("[刀库] 补刀 位号=%1").arg(pos));
        emit replishedTool(pos);
    }
    emit upDateToolMagazineRequest();
}

void MainWindow::on_tool_out_clicked()
{
    QTableWidgetItem *item = ui->tooltablewidget->currentItem();
    if (item)
    {
        int row = item->row();
        int column = item->column();
        int pos = column + 6 * row + 1;
        OpLog::action(QStringLiteral("[刀库] 清刀 位号=%1").arg(pos));
        emit clearedTool(pos);
    }
    emit upDateToolMagazineRequest();
}

void MainWindow::on_tool_inall_clicked()
{
    OpLog::action(QStringLiteral("[刀库] 全部补刀"));
    emit replishedTool(0);
    emit upDateToolMagazineRequest();
}

void MainWindow::on_SaveConfig_clicked()
{
    OpLog::action(QStringLiteral("[配置] 保存配置"));
    // 从配置树动态读值：遍历每个组节点下的叶子，按 group/key 写回 JSON
    nlohmann::ordered_json ConfigJson;
    if (!m_config_tree) { emit saveConfigRequest(ConfigJson); return; }

    for (int r = 0; r < m_config_tree->topLevelItemCount(); r++) {
        QTreeWidgetItem* g = m_config_tree->topLevelItem(r);
        QString gkey = g->data(0, Qt::UserRole).toString();
        if (gkey.isEmpty()) continue;
        // 组下只有一个与组同名的叶子 → 组本身是标量/数组，直接写在组上
        if (g->childCount() == 1 && g->child(0)->data(0, Qt::UserRole + 1).toString() == gkey) {
            QTreeWidgetItem* row = g->child(0);
            int type = row->data(0, Qt::UserRole).toInt();
            const QString v = row->text(1).trimmed();
            if (type == 0) ConfigJson[gkey.toStdString()] = v.toStdString();
            else if (type == 1) ConfigJson[gkey.toStdString()] = v.toInt();
            else if (type == 2) ConfigJson[gkey.toStdString()] = v.toDouble();
            else {
                try { ConfigJson[gkey.toStdString()] = nlohmann::json::parse(v.toStdString(), nullptr, false); }
                catch (...) { ConfigJson[gkey.toStdString()] = v.toStdString(); }
            }
            continue;
        }
        for (int c = 0; c < g->childCount(); c++) {
            QTreeWidgetItem* row = g->child(c);
            QString kkey = row->data(0, Qt::UserRole + 1).toString();
            int type = row->data(0, Qt::UserRole).toInt();
            const QString v = row->text(1).trimmed();
            if (type == 0) ConfigJson[gkey.toStdString()][kkey.toStdString()] = v.toStdString();
            else if (type == 1) ConfigJson[gkey.toStdString()][kkey.toStdString()] = v.toInt();
            else if (type == 2) ConfigJson[gkey.toStdString()][kkey.toStdString()] = v.toDouble();
            else {
                try { ConfigJson[gkey.toStdString()][kkey.toStdString()] = nlohmann::json::parse(v.toStdString(), nullptr, false); }
                catch (...) { ConfigJson[gkey.toStdString()][kkey.toStdString()] = v.toStdString(); }
            }
        }
    }
    emit saveConfigRequest(ConfigJson);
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
    m_processTableSyncing = true;   // 插入过程中逐格 setItem 会触发 itemChanged，先屏蔽，末尾统一落盘
    ui->processTableWidget->insertRow(currentRow + up_or_down);
    int newRow = currentRow + up_or_down;
    QTableWidgetItem* newNameItem = new QTableWidgetItem(ui->processName->text());
    newNameItem->setFlags(Qt::ItemIsSelectable | Qt::ItemIsEnabled | Qt::ItemIsEditable);  // 名称列可改，改完立刻落盘
    ui->processTableWidget->setItem(newRow, 0, newNameItem);
    QComboBox *newCb = new QComboBox();
    for (int t = 1; t < unit_name.size(); t++)
        newCb->addItem(QString("%1-%2").arg(t).arg(unit_name[t]), t);
    newCb->setCurrentIndex(type - 1);
    ui->processTableWidget->setCellWidget(newRow, 1, newCb);
    connect(newCb, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int idx) {
        // 行号按控件现查：插入/删除行后固定行号会指错行，落盘就会串行
        QComboBox *cb = qobject_cast<QComboBox *>(sender());
        if (!cb)
            return;
        int newRow = -1;
        for (int i = 0; i < ui->processTableWidget->rowCount(); ++i)
            if (ui->processTableWidget->cellWidget(i, 1) == cb) { newRow = i; break; }
        if (newRow < 0)
            return;
        int t = idx + 1;
        m_processTableSyncing = true;
        QTableWidgetItem *ni = ui->processTableWidget->item(newRow, 3);
        if (ni) ni->setText((t >= 0 && t < unit_name.size()) ? unit_name[t] : QString("未知(%1)").arg(t));
        QTableWidgetItem *di = ui->processTableWidget->item(newRow, 2);
        if (di)
        {
            // 1~7、10 都需要执行参数（后端 ProcessFlowTypeData 会直接读 data），8/9 不需要
            bool need_data = (t >= 1 && t <= 7) || t == 10;
            if (!need_data)
                di->setText("--");
            else if (di->text().trimmed().isEmpty() || di->text().trimmed() == "--")
                di->setText("0");
        }
        m_processTableSyncing = false;
        refreshProcessTableSnapshot();
        persistProcessFlow();
    });
    QString data = "--";
    int n = 0;
    if (1 == type || 2 == type || 3 == type || 4 == type || 5 == type || 6 == type || 7 == type || 10 == type)
    {
        n = ui->processData->text().size();
        data = n == 0 ? "--" : ui->processData->text();
        //data = ui->processData->text().size() ==;
    }
    ui->processTableWidget->setItem(newRow, 2, new QTableWidgetItem(data));
    QTableWidgetItem *unitItem = new QTableWidgetItem(unit_name[type]);
    unitItem->setFlags(unitItem->flags() & ~Qt::ItemIsEditable);
    ui->processTableWidget->setItem(newRow, 3, unitItem);

    m_processTableSyncing = false;
    refreshProcessTableSnapshot();
    OpLog::action(QStringLiteral("[工艺] 插入工艺步「%1」类型=%2 数据=%3")
                      .arg(ui->processName->text())
                      .arg(type)
                      .arg(data));
    persistProcessFlow();   // 插入后立刻写回 process.json 与 process_library.json
}

void MainWindow::on_deleteProcess_clicked()
{
    int currentRow = ui->processTableWidget->currentRow();
    if (currentRow < 0)
    {
        QMessageBox::warning(this, tr("删除工艺失败"), tr("未指定删除行"));
        return;
    }
    m_processTableSyncing = true;
    ui->processTableWidget->removeRow(currentRow);
    m_processTableSyncing = false;

    refreshProcessTableSnapshot();
    OpLog::action(QStringLiteral("[工艺] 删除第 %1 行").arg(currentRow + 1));
    persistProcessFlow();   // 删除后立刻写回 process.json 与 process_library.json
}

void MainWindow::on_auto_pwm_set_clicked()
{
    int16_t pwm_value = ui->auto_pwm_value->text().toInt() * 10;
    OpLog::action(QStringLiteral("[电机] 自动 PWM 设定=%1").arg(pwm_value));
    emit setAutoPwmSet(pwm_value);
}

void MainWindow::on_manual_pwm_begin_clicked()
{
    int16_t pwm_value = ui->manual_pwm_value->text().toInt() * 10;
    OpLog::action(QStringLiteral("[电机] 手动 PWM 设定=%1").arg(pwm_value));
    emit setManualPwmSet(pwm_value);
}

void MainWindow::on_manual_pwm_end_clicked()
{
    OpLog::action(QStringLiteral("[电机] 手动 PWM 停止"));
    emit stopManualPwmSet();
}

void MainWindow::on_switchUserButton_clicked()
{
    // 发出切换用户信号
    OpLog::action(QStringLiteral("[用户] 请求切换用户"));
    emit switchUserRequest();
}

void MainWindow::onTaskFinished(int result)
{
    OpLog::action(QStringLiteral("[任务] 结束 结果码=%1").arg(result));
    QString res_str;
    if (0 == result)
    {
        res_str = "完成";
    }
    else if (1 == result)
    {
        res_str = "因停止中断";
        if (0 == ui->comboBox->currentIndex())
        {
            res_str += QString("于%1处").arg(m_device_state->m_process_index);
        }
    }
    else
    {
        res_str = "因异常中断";
        if (0 == ui->comboBox->currentIndex())
        {
            res_str += QString("于%1处").arg(m_device_state->m_process_index);
        }
    }
    QMessageBox::information(this, tr("任务完成"), tr("任务结果：%1").arg(res_str));

    // 跑完一轮，把本轮线扫轮廓 / 点云 / 打磨终止量重读一遍
    refreshViewerPages();
}

void MainWindow::onDeviceStateUpdated(const std::shared_ptr<DeviceState> &state)
{
    // 在这里处理设备状态更新的逻辑
    if (!m_device_state)
    {
        m_device_state = std::make_shared<DeviceState>(*state);
    }
    else
    {
        m_device_state = state;
    }
    // 更新UI显示
    ui->liststatelabel->setText(QString("当期工艺步:%1").arg(state->m_process_index));
    if (0xFF != state->m_run_state && state->m_run_state < (uint8_t)unit_name.size())
    {
        ui->run_unit->setText(QString("当期执行单元:%1").arg(unit_name[state->m_run_state]));
    }
    else
    {
        ui->run_unit->setText(QString("当期执行单元:未执行"));
    }
    if (state->m_cmd_state >= 0 && state->m_cmd_state < state_name.size())
    {
        ui->run_state->setText(QString("当期执行状态:%1").arg(state_name[state->m_cmd_state]));
    }
    ui->run_error->setText(QString("错误代码:%1").arg(state->m_error));
    if (state->m_motor_params.find("motor_voltage") != state->m_motor_params.end())
    {
        ui->voltage->setText(QString::number(state->m_motor_params.at("motor_voltage")));
    }
    if (state->m_motor_params.find("motor_current") != state->m_motor_params.end())
    {
        ui->current->setText(QString::number(state->m_motor_params.at("motor_current")));
    }
    if (state->m_motor_params.find("motor_accuracy") != state->m_motor_params.end())
    {
        ui->accuracy->setText(QString::number(state->m_motor_params.at("motor_accuracy")));
    }
    if (state->m_motor_params.find("motor_pwm") != state->m_motor_params.end())
    {
        ui->pwm->setText(QString::number(state->m_motor_params.at("motor_pwm")));
    }
    if (state->m_motor_params.find("motor_speed") != state->m_motor_params.end())
    {
        ui->speed->setText(QString::number(state->m_motor_params.at("motor_speed")));
    }
    if (state->m_motor_params.find("motor_temperature") != state->m_motor_params.end())
    {
        ui->temperature->setText(QString::number(state->m_motor_params.at("motor_temperature")));
    }
}
void MainWindow::onDeviceConfigUpdated(const std::shared_ptr<Config::SystemConfig> &config)
{
    // 在这里处理设备配置更新的逻辑
    if (!m_device_config)
    {
        m_device_config = std::make_shared<Config::SystemConfig>(*config);
    }
    else
    {
        *m_device_config = *config;
    }

    // 更新UI显示
    // 工艺表格只在切页/拉取/增删时刷新，不在每秒配置回调里重建（否则双击编辑器被清掉）
    // 更新配置页面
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

    // 同步到配置树：增量补建组/叶子，已存在节点只更新值
    if (m_config_tree) {
        auto groupCn = kGroupCn();
        // 按英文 group key 索引现有组节点
        QMap<QString, QTreeWidgetItem*> existingGroups;
        for (int r = 0; r < m_config_tree->topLevelItemCount(); r++) {
            QTreeWidgetItem* g = m_config_tree->topLevelItem(r);
            existingGroups[g->data(0, Qt::UserRole).toString()] = g;
        }
        for (auto it = config->config.begin(); it != config->config.end(); ++it) {
            QString gkey = QString::fromStdString(it.key());
            auto& jv = it.value();
            QTreeWidgetItem* g = existingGroups.value(gkey, nullptr);
            if (!g) {
                QString gname = groupCn.value(gkey, gkey);
                g = new QTreeWidgetItem(m_config_tree, QStringList() << gname << "");
                g->setFirstColumnSpanned(true);
                g->setFlags(g->flags() & ~Qt::ItemIsEditable);
                g->setData(0, Qt::UserRole, gkey);
            }
            // 组下 key → 现有叶子
            QMap<QString, QTreeWidgetItem*> existingKeys;
            for (int c = 0; c < g->childCount(); c++) {
                existingKeys[g->child(c)->data(0, Qt::UserRole + 1).toString()] = g->child(c);
            }
            auto addLeaf = [&](const QString& kkey, const nlohmann::json& kv) {
                int type = kv.is_string() ? 0 : (kv.is_number_integer() ? 1 : (kv.is_number() ? 2 : 3)); // 3=array/bool/其它
                QString v;
                if (type == 0) v = QString::fromStdString(kv.get<std::string>());
                else if (type == 1) v = QString::number(kv.get<int64_t>());
                else if (type == 2) v = QString::number(kv.get<double>());
                else v = QString::fromStdString(kv.dump());  // 数组/其它类型直接序列化
                QTreeWidgetItem* row = existingKeys.value(kkey, nullptr);
                if (!row) {
                    row = new QTreeWidgetItem(g, QStringList() << kkey << "");
                    row->setFlags(Qt::ItemIsSelectable | Qt::ItemIsEnabled | Qt::ItemIsEditable);
                    row->setData(0, Qt::UserRole, type);
                    row->setData(0, Qt::UserRole + 1, kkey);
                } else {
                    row->setData(0, Qt::UserRole, type);
                }
                if (row->text(1) != v) row->setText(1, v);
            };
            if (jv.is_object()) {
                for (auto kit = jv.begin(); kit != jv.end(); ++kit) {
                    addLeaf(QString::fromStdString(kit.key()), kit.value());
                }
            } else {
                // 顶层非 object（数组/标量）：组下挂一个与组同名的叶子
                addLeaf(gkey, jv);
            }
            m_config_tree->expandItem(g);
        }
    }
}

void MainWindow::onToolMagazineUpdated(const std::vector<int> &cut_tools, const std::vector<int> &grind_tools)
{
    // 不是insertRow而是setItem会覆盖原有数据
    ui->tooltablewidget->clearContents();
    for (int i = 0; i < cut_tools.size(); i++)
    {
        QTableWidgetItem *item = new QTableWidgetItem(QString::number(cut_tools[i]));
        ui->tooltablewidget->setItem(i / 6, i % 6, item);
    }
    // 第六列开始为打磨刀具
    for (int i = 0; i < grind_tools.size(); i++)
    {
        QTableWidgetItem *item = new QTableWidgetItem(QString::number(grind_tools[i]));
        ui->tooltablewidget->setItem((i + cut_tools.size()) / 6, (i + cut_tools.size()) % 6, item);
    }
}

int MainWindow::initUI()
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

    // 2. 设置窗口背景为白色（防止黑色闪现）
    QPalette palette;
    palette.setColor(QPalette::Window, Qt::white);
    this->setPalette(palette);
    this->setAutoFillBackground(true);
    this->setWindowFlags(Qt::FramelessWindowHint);
    // 向左侧列表添加选项
    ui->listWidget->addItem("执行工艺");
    ui->listWidget->addItem("刀库管理");
    ui->listWidget->addItem("查看日志");
    ui->listWidget->addItem("录入轨迹");
    ui->listWidget->addItem("编辑配置");
    ui->listWidget->addItem("工艺配方");
    ui->listWidget->addItem("电机管理");
    ui->listWidget->addItem("线扫轮廓");
    ui->listWidget->addItem("点云");
    ui->listWidget->addItem("机器人点云");
    ui->listWidget->addItem("工艺知识库");

    // 2026-11-25 隐藏左侧“点云”菜单入口（listWidget 第 8 项）。
    // 仅 setHidden 隐藏该行，不移除 item，故 listWidget 行号与 stackedWidget 页索引的对应关系不变；
    // 原生 PointCloudPage 仍保留在 stackedWidget 中，只是无法从导航进入。恢复时删除下一行即可。
    // 注意：“机器人点云”为第 9 项，按当前需求保留显示。
    ui->listWidget->item(8)->setHidden(true);

    // 线扫轮廓 / 点云两个页面：原生 Qt 实现，直接读 ./depend/11 与 ./tmp 里的产出
    m_laser_page = new LaserProfilePage(this);
    ui->stackedWidget->addWidget(m_laser_page);
    m_pointcloud_page = new PointCloudPage(this);
    ui->stackedWidget->addWidget(m_pointcloud_page);

    // 机器人点云：地址栏 + 独立查看器（独立 profile 的 Firefox 干净普通窗口，默认平台 8021 根地址）
    m_robot_web_page = new RobotWebPage(this);
    ui->stackedWidget->addWidget(m_robot_web_page);

    // 工艺配方页：从 process_library.json 拉取配方写到 process.json
    m_recipe_page = new QWidget(this);
    QVBoxLayout *rv = new QVBoxLayout(m_recipe_page);
    rv->setContentsMargins(16, 14, 16, 14);
    rv->setSpacing(10);
    QLabel *rt = new QLabel("工艺知识库", m_recipe_page);
    rt->setStyleSheet("font-size:17px;font-weight:bold;color:rgba(10,132,255,92%);");
    m_recipe_list = new QListWidget(m_recipe_page);
    m_recipe_list->setStyleSheet("QListWidget{border:1px solid rgba(10,132,255,18%);border-radius:8px;padding:4px;}"
                                 "QListWidget::item{padding:8px;border-bottom:1px solid #f0f0f0;}"
                                 "QListWidget::item:selected{background:rgba(10,132,255,15%);}");
    QPushButton *pullBtn = new QPushButton("拉取", m_recipe_page);
    m_recipe_new_btn = new QPushButton("新增", m_recipe_page);
    m_recipe_del_btn = new QPushButton("删除", m_recipe_page);
    QString btnStyle = "QPushButton{background:rgba(10,132,255,10%);border:1px solid rgba(10,132,255,30%);"
                       "color:rgba(10,132,255,92%);padding:8px 20px;border-radius:8px;}";
    pullBtn->setStyleSheet(btnStyle);
    m_recipe_new_btn->setStyleSheet(btnStyle);
    m_recipe_del_btn->setStyleSheet(btnStyle);
    pullBtn->setCursor(Qt::PointingHandCursor);
    m_recipe_new_btn->setCursor(Qt::PointingHandCursor);
    m_recipe_del_btn->setCursor(Qt::PointingHandCursor);
    connect(pullBtn, &QPushButton::clicked, this, &MainWindow::onPullRecipe);
    connect(m_recipe_new_btn, &QPushButton::clicked, this, &MainWindow::onNewRecipe);
    connect(m_recipe_del_btn, &QPushButton::clicked, this, &MainWindow::onDeleteRecipe);
    QHBoxLayout *btnRow = new QHBoxLayout();
    btnRow->addWidget(pullBtn);
    btnRow->addWidget(m_recipe_new_btn);
    btnRow->addWidget(m_recipe_del_btn);
    btnRow->addStretch();
    rv->addWidget(rt);
    rv->addWidget(m_recipe_list, 1);
    rv->addLayout(btnRow);
    ui->stackedWidget->addWidget(m_recipe_page);
    loadRecipeLibrary();
    detectCurrentRecipe();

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
    unit_name.append("纠偏");

    // 列宽自适应
    ui->processTableWidget->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    ui->processTableWidget->setColumnCount(4);
    ui->processTableWidget->setHorizontalHeaderLabels(QStringList() << "工艺步名称" << "单元类型" << "单元数据" << "单元名称");
    ui->processData->setValidator(new QIntValidator(0, 10000000, this));
    // 表格里直接改（工艺步名称 / 单元数据 / 单元类型）要立刻落盘到 process.json 与 process_library.json
    connect(ui->processTableWidget, &QTableWidget::itemChanged,
            this, &MainWindow::onProcessTableEdited);
    // 表格初始化
    ui->tooltablewidget->setColumnCount(6);
    ui->tooltablewidget->setHorizontalHeaderLabels(QStringList() << "列1" << "列2" << "列3" << "列4" << "列5" << "列6");
    // 列宽自适应
    ui->tooltablewidget->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    // 行距增大并且自适应
    ui->tooltablewidget->verticalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    // 填入60个数据
    for (int i = 0; i < 60; i++)
    {
        if (i % 6 == 0)
        {
            ui->tooltablewidget->insertRow(ui->tooltablewidget->rowCount());
        }
        QTableWidgetItem *item = new QTableWidgetItem(QString::number(0));
        ui->tooltablewidget->setItem(i / 6, i % 6, item);
    }
    return 0;
}

int MainWindow::initAllDataModels()
{

    emit upDateDeviceConfigRequest();
    emit upDateToolMagazineRequest();
    return 0;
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

void MainWindow::initConfigTree(){
    // 隐藏旧控件，但保留"保存配置"按钮
    const auto kids = ui->editconfigpage->findChildren<QWidget*>();
    for (auto* k : kids) {
        if (k == ui->SaveConfig) continue;
        k->hide();
    }

    m_config_tree = new QTreeWidget(ui->editconfigpage);
    m_config_tree->setColumnCount(2);
    m_config_tree->setHeaderLabels(QStringList() << "参数" << "值");
    m_config_tree->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    m_config_tree->header()->setSectionResizeMode(1, QHeaderView::Stretch);
    m_config_tree->setAlternatingRowColors(true);
    m_config_tree->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed);
    // 节点在 onDeviceConfigUpdated 里根据 config JSON 动态建立，这里不写死

    // 清空 editconfigpage 原有 layout 里的所有 item（widget 全部 hide，SaveConfig 留用）
    if (auto* old = ui->editconfigpage->layout()) {
        while (old->count()) {
            QLayoutItem* item = old->takeAt(0);
            QWidget* w = item->widget();
            if (w && w != ui->SaveConfig) w->hide();
            // SaveConfig 会在新 layout 里重新 addWidget，不 delete
            if (w != ui->SaveConfig) delete item;
        }
        delete old;
    }
    auto* L = new QVBoxLayout(ui->editconfigpage);
    L->setContentsMargins(6,6,6,6);
    L->addWidget(m_config_tree, 1);
    L->addWidget(ui->SaveConfig);
}

void MainWindow::initEditProcess(){
    ui->processTableWidget->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    ui->processTableWidget->setColumnCount(4);
    ui->processTableWidget->setHorizontalHeaderLabels(QStringList() << "工艺步名称" << "单元类型" << "单元数据"<<"单元名称");
    ui->processData->setValidator(new QIntValidator(0, 10000000, this));
    ui->processTableWidget->setRowCount(0);
    ui->processTableWidget->verticalHeader()->setDefaultSectionSize(40);
    ui->processTableWidget->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed);
    if(m_device_worker == nullptr) return;
    auto* config = m_device_worker->getConfig();
    if(config == nullptr) return;
    ui->processTableWidget->blockSignals(true);
    uint32_t process_index=0;
    for (process_index=0;process_index<config->process_flow_elements.size() ;process_index++)
    {
        int row = ui->processTableWidget->rowCount();
        ui->processTableWidget->insertRow(row);

        QString stepName = QString::fromStdString(config->process_flow_elements[process_index]);
        QTableWidgetItem *nameItem = new QTableWidgetItem(stepName);
        nameItem->setFlags(Qt::ItemIsSelectable | Qt::ItemIsEnabled | Qt::ItemIsEditable);  // 名称列可改，改完立刻落盘
        ui->processTableWidget->setItem(row, 0, nameItem);

        int type=config->process["ProcessFlow"][config->process_flow_elements[process_index]]["type"].get<int32_t>();

        // 类型列用下拉框
        QComboBox *typeCb = new QComboBox();
        for (int t = 1; t < unit_name.size(); t++)
            typeCb->addItem(QString("%1-%2").arg(t).arg(unit_name[t]), t);
        typeCb->setCurrentIndex(type - 1);
        ui->processTableWidget->setCellWidget(row, 1, typeCb);
        connect(typeCb, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int idx) {
            // 行号按控件现查：插入/删除行后固定行号会指错行，落盘就会串行
            QComboBox *cb = qobject_cast<QComboBox *>(sender());
            if (!cb)
                return;
            int row = -1;
            for (int i = 0; i < ui->processTableWidget->rowCount(); ++i)
                if (ui->processTableWidget->cellWidget(i, 1) == cb) { row = i; break; }
            if (row < 0)
                return;
            int t = idx + 1;
            m_processTableSyncing = true;
            QTableWidgetItem *ni = ui->processTableWidget->item(row, 3);
            if (ni) ni->setText((t >= 0 && t < unit_name.size()) ? unit_name[t] : QString("未知(%1)").arg(t));
            QTableWidgetItem *di = ui->processTableWidget->item(row, 2);
            if (di)
            {
                // 1~7、10 都需要执行参数，8/9 不需要
                bool need_data = (t >= 1 && t <= 7) || t == 10;
                if (!need_data)
                    di->setText("--");
                else if (di->text().trimmed().isEmpty() || di->text().trimmed() == "--")
                    di->setText("0");
            }
            m_processTableSyncing = false;
            refreshProcessTableSnapshot();
            persistProcessFlow();
        });

        QString data="--";
        if ((type >= 1 && type <= 7) || type == 10)
        {
            const nlohmann::ordered_json &step =
                config->process["ProcessFlow"][config->process_flow_elements[process_index]];
            if (step.contains("data") && step["data"].is_number_integer())
                data = QString::number(step["data"].get<int32_t>());
            else
                data = "0";
        }
        QTableWidgetItem *dataItem = new QTableWidgetItem(data);
        dataItem->setFlags(Qt::ItemIsSelectable | Qt::ItemIsEditable | Qt::ItemIsEnabled);
        ui->processTableWidget->setItem(row, 2, dataItem);

        QString unit = (type >= 0 && type < unit_name.size()) ? unit_name[type] : QStringLiteral("未知(%1)").arg(type);
        QTableWidgetItem *unitItem = new QTableWidgetItem(unit);
        unitItem->setFlags(unitItem->flags() & ~Qt::ItemIsEditable);
        ui->processTableWidget->setItem(row, 3, unitItem);
    }
    ui->processTableWidget->blockSignals(false);
    refreshProcessTableSnapshot();
}

// 表格 → ProcessFlow（保持表格行序）。
// 1~7 与 10 一律写出 data：后端 ProcessFlowTypeData() 会直接取 ["data"]，
// 字段缺失时 nlohmann 会抛 type_error，所以宁可写 0 也不能省。
nlohmann::ordered_json MainWindow::buildProcessFlowFromTable() const
{
    nlohmann::ordered_json flow = nlohmann::ordered_json::object();
    if (!ui || !ui->processTableWidget)
        return flow;

    int rows = ui->processTableWidget->rowCount();
    for (int i = 0; i < rows; ++i)
    {
        QTableWidgetItem *nameItem = ui->processTableWidget->item(i, 0);
        QComboBox *cb = qobject_cast<QComboBox *>(ui->processTableWidget->cellWidget(i, 1));
        if (!nameItem || !cb)
            continue;

        std::string name = nameItem->text().trimmed().toStdString();
        if (name.empty())
            continue;

        int type = cb->currentIndex() + 1;
        nlohmann::ordered_json step = nlohmann::ordered_json::object();
        step["type"] = type;
        if ((type >= 1 && type <= 7) || type == 10)
        {
            int data = 0;
            QTableWidgetItem *dataItem = ui->processTableWidget->item(i, 2);
            if (dataItem)
            {
                bool ok = false;
                int v = dataItem->text().trimmed().toInt(&ok);
                if (ok)
                    data = v;
            }
            step["data"] = data;
        }
        flow[name] = step;
    }
    return flow;
}

// 记录每行的名称/数据，供编辑校验失败时回退
void MainWindow::refreshProcessTableSnapshot()
{
    m_processNameSnapshot.clear();
    m_processDataSnapshot.clear();
    if (!ui || !ui->processTableWidget)
        return;

    int rows = ui->processTableWidget->rowCount();
    for (int i = 0; i < rows; ++i)
    {
        QTableWidgetItem *nameItem = ui->processTableWidget->item(i, 0);
        if (nameItem)
            m_processNameSnapshot[i] = nameItem->text().trimmed();
        QTableWidgetItem *dataItem = ui->processTableWidget->item(i, 2);
        if (dataItem)
            m_processDataSnapshot[i] = dataItem->text().trimmed();
    }
}

// 统一落盘：config/process.json（经后端 SaveProcess + InitProcess）与
// config/process_library.json（当前正在编辑的配方）
void MainWindow::persistProcessFlow()
{
    if (m_processTableSyncing)
        return;

    nlohmann::ordered_json doc = nlohmann::ordered_json::object();
    doc["ProcessFlow"] = buildProcessFlowFromTable();

    emit insertProcessRequest(doc);

    if (m_current_recipe_name.isEmpty())
        detectCurrentRecipe();
    syncTableToKnowledgeBase();
}

// 表格内联编辑的统一入口：校验 → 落盘
void MainWindow::onProcessTableEdited(QTableWidgetItem *item)
{
    if (m_processTableSyncing || !item)
        return;

    int row = item->row();
    int col = item->column();

    if (0 == col)
    {
        QString name = item->text().trimmed();
        bool invalid = name.isEmpty();
        if (!invalid)
        {
            int rows = ui->processTableWidget->rowCount();
            for (int i = 0; i < rows; ++i)
            {
                if (i == row)
                    continue;
                QTableWidgetItem *other = ui->processTableWidget->item(i, 0);
                if (other && other->text().trimmed() == name)
                {
                    invalid = true;
                    break;
                }
            }
        }
        if (invalid)
        {
            QString old = m_processNameSnapshot.value(row);
            m_processTableSyncing = true;
            item->setText(old);
            m_processTableSyncing = false;
            QMessageBox::warning(this, tr("工艺步名称无效"),
                                 name.isEmpty() ? tr("工艺步名称不能为空")
                                                : tr("工艺步名称「%1」已存在").arg(name));
            return;
        }
        if (name != item->text())
        {
            m_processTableSyncing = true;
            item->setText(name);
            m_processTableSyncing = false;
        }
        m_processNameSnapshot[row] = name;
    }
    else if (2 == col)
    {
        QString text = item->text().trimmed();
        if (!text.isEmpty() && text != "--")
        {
            bool ok = false;
            int v = text.toInt(&ok);
            if (!ok)
            {
                QString old = m_processDataSnapshot.value(row);
                m_processTableSyncing = true;
                item->setText(old.isEmpty() ? QString("--") : old);
                m_processTableSyncing = false;
                QMessageBox::warning(this, tr("单元数据无效"), tr("单元数据必须是整数：%1").arg(text));
                return;
            }
            QString canon = QString::number(v);
            if (canon != item->text())
            {
                m_processTableSyncing = true;
                item->setText(canon);
                m_processTableSyncing = false;
            }
            m_processDataSnapshot[row] = canon;
        }
        else
        {
            m_processDataSnapshot[row] = text;
        }
    }
    else
    {
        return;   // 单元名称列是派生显示，不落盘
    }

    QTableWidgetItem *nameCell = ui->processTableWidget->item(row, 0);
    QString step_name = nameCell ? nameCell->text().trimmed() : QStringLiteral("-");
    if (0 == col)
        OpLog::action(QStringLiteral("[工艺] 工艺步名称改为「%1」").arg(step_name));
    else
        OpLog::action(QStringLiteral("[工艺] 步「%1」单元数据改为 %2").arg(step_name).arg(item->text().trimmed()));

    persistProcessFlow();
}

void MainWindow::loadRecipeLibrary()
{
    if (!m_recipe_list) return;
    m_recipe_list->clear();
    QFile f("./config/process_library.json");
    if (!f.open(QIODevice::ReadOnly))
    {
        return;
    }
    QByteArray raw = f.readAll();
    f.close();
    try {
        auto lib = nlohmann::ordered_json::parse(raw.toStdString());
        for (auto it = lib.begin(); it != lib.end(); ++it)
        {
            m_recipe_list->addItem(QString::fromStdString(it.key()));
        }
    } catch (...) {
    }
}

void MainWindow::onPullRecipe()
{
    QListWidgetItem *item = m_recipe_list->currentItem();
    if (!item)
    {
        return;
    }
    QString name = item->text();
    QFile f("./config/process_library.json");
    if (!f.open(QIODevice::ReadOnly)) return;
    QByteArray raw = f.readAll();
    f.close();
    try {
        auto lib = nlohmann::ordered_json::parse(raw.toStdString());
        if (!lib.contains(name.toStdString())) return;
        auto recipe = lib[name.toStdString()];
        QFile out("./config/process.json");
        if (out.open(QIODevice::WriteOnly | QIODevice::Truncate))
        {
            QByteArray bytes = QByteArray::fromStdString(recipe.dump());
            out.write(bytes);
            out.close();
            m_current_recipe_name = name;
            OpLog::action(QStringLiteral("[配方] 拉取「%1」到当前工艺").arg(name));
            // 通知后端 SaveProcess + InitProcess，把内存里的工艺也更新
            emit insertProcessRequest(recipe);
            // 刷新工艺编辑表格
            initEditProcess();
        }
    } catch (...) {
    }
}

bool MainWindow::saveRecipeLibrary(const nlohmann::ordered_json &lib)
{
    QFile out("./config/process_library.json");
    if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate)) return false;
    QByteArray bytes = QByteArray::fromStdString(lib.dump(2));
    out.write(bytes);
    out.close();
    return true;
}

void MainWindow::onNewRecipe()
{
    QDialog dlg(m_recipe_page);
    dlg.setWindowTitle("新增配方");
    dlg.resize(500, 400);
    QVBoxLayout *v = new QVBoxLayout(&dlg);

    QLineEdit *nameEdit = new QLineEdit(&dlg);
    nameEdit->setPlaceholderText("配方名称");
    v->addWidget(new QLabel("配方名称:", &dlg));
    v->addWidget(nameEdit);

    QTableWidget *steps = new QTableWidget(0, 4, &dlg);
    steps->setHorizontalHeaderLabels(QStringList() << "工艺步名称" << "单元类型" << "单元数据" << "单元名称");
    steps->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    v->addWidget(new QLabel("工艺步骤:", &dlg));
    v->addWidget(steps, 1);

    QStringList types;
    types << "1-粗定位" << "2-精定位" << "3-变位机旋转" << "4-打磨" << "5-切割"
          << "6-换刀" << "7-刀具检测" << "8-翻转工件" << "9-退出工件" << "10-纠偏";
    QStringList typeNames;
    typeNames << "粗定位" << "精定位" << "变位机旋转" << "打磨" << "切割"
              << "换刀" << "刀具检测" << "翻转工件" << "退出工件" << "纠偏";

    auto addRow = [&]() {
        int r = steps->rowCount();
        steps->insertRow(r);
        steps->setItem(r, 0, new QTableWidgetItem(QString::number(r)));
        QComboBox *cb = new QComboBox();
        cb->addItems(types);
        steps->setCellWidget(r, 1, cb);
        steps->setItem(r, 2, new QTableWidgetItem("0"));
        QTableWidgetItem *nameItem = new QTableWidgetItem(typeNames[0]);
        nameItem->setFlags(nameItem->flags() & ~Qt::ItemIsEditable);
        steps->setItem(r, 3, nameItem);
        QObject::connect(cb, QOverload<int>::of(&QComboBox::currentIndexChanged), steps, [steps, r, typeNames](int idx) {
            QTableWidgetItem *it = steps->item(r, 3);
            if (it && idx >= 0 && idx < typeNames.size()) it->setText(typeNames[idx]);
        });
    };

    QHBoxLayout *rowBtns = new QHBoxLayout();
    QPushButton *addRowBtn = new QPushButton("加一步", &dlg);
    QPushButton *delRowBtn = new QPushButton("删一步", &dlg);
    rowBtns->addWidget(addRowBtn);
    rowBtns->addWidget(delRowBtn);
    rowBtns->addStretch();
    v->addLayout(rowBtns);
    connect(addRowBtn, &QPushButton::clicked, addRow);
    connect(delRowBtn, &QPushButton::clicked, &dlg, [steps]() {
        if (steps->rowCount() <= 1) {
            QMessageBox::information(steps, "提示", "至少保留一个步骤");
            return;
        }
        int r = steps->currentRow();
        if (r < 0) {
            QList<QTableWidgetItem*> sel = steps->selectedItems();
            if (!sel.isEmpty()) r = sel.first()->row();
        }
        if (r < 0) r = steps->rowCount() - 1;
        steps->removeRow(r);
    });

    QDialogButtonBox *bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    v->addWidget(bb);
    connect(bb, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);

    if (dlg.exec() != QDialog::Accepted) return;

    QString name = nameEdit->text().trimmed();
    if (name.isEmpty()) { QMessageBox::warning(&dlg, "提示", "配方名称不能为空"); return; }

    QFile f("./config/process_library.json");
    nlohmann::ordered_json lib;
    if (f.open(QIODevice::ReadOnly)) {
        lib = nlohmann::ordered_json::parse(f.readAll().toStdString());
        f.close();
    }
    if (lib.contains(name.toStdString())) {
        QMessageBox::warning(&dlg, "提示", "同名配方已存在");
        return;
    }

    nlohmann::ordered_json flow;
    for (int r = 0; r < steps->rowCount(); r++) {
        QTableWidgetItem *ni = steps->item(r, 0);
        QComboBox *cb = qobject_cast<QComboBox*>(steps->cellWidget(r, 1));
        QTableWidgetItem *di = steps->item(r, 2);
        if (!ni || !cb || !di) continue;
        QString stepName = ni->text().trimmed();
        if (stepName.isEmpty()) continue;
        int type = cb->currentIndex() + 1;
        int data = di->text().toInt();
        flow[stepName.toStdString()] = {{"type", type}};
        if (type==2||type==3||type==4||type==5||type==6||type==7||type==10) {
            flow[stepName.toStdString()]["data"] = data;
        }
    }
    if (flow.empty()) { QMessageBox::warning(&dlg, "提示", "至少添加一个步骤"); return; }

    lib[name.toStdString()] = {{"ProcessFlow", flow}};
    if (saveRecipeLibrary(lib)) {
        loadRecipeLibrary();
        QMessageBox::information(&dlg, "完成", "配方已保存");
        OpLog::action(QStringLiteral("[配方] 新增「%1」").arg(name));
    } else {
        QMessageBox::critical(&dlg, "错误", "写入 process_library.json 失败");
    }
}

void MainWindow::onDeleteRecipe()
{
    QListWidgetItem *item = m_recipe_list->currentItem();
    if (!item) return;

    QString name = item->text();
    auto ret = QMessageBox::question(this, "确认删除",
        QString("确定删除配方「%1」吗？").arg(name),
        QMessageBox::Yes | QMessageBox::No);
    if (ret != QMessageBox::Yes) return;

    QFile f("./config/process_library.json");
    if (!f.open(QIODevice::ReadOnly)) return;
    nlohmann::ordered_json lib = nlohmann::ordered_json::parse(f.readAll().toStdString());
    f.close();
    lib.erase(name.toStdString());
    if (saveRecipeLibrary(lib)) {
        loadRecipeLibrary();
        OpLog::action(QStringLiteral("[配方] 删除「%1」").arg(name));
    }
}

void MainWindow::syncTableToKnowledgeBase()
{
    if (m_current_recipe_name.isEmpty()) return; // 不是从知识库拉的，不回写
    QFile f("./config/process_library.json");
    if (!f.open(QIODevice::ReadOnly)) return;
    nlohmann::ordered_json lib;
    try {
        lib = nlohmann::ordered_json::parse(f.readAll().toStdString());
    } catch (...) { return; }
    f.close();

    nlohmann::ordered_json flow = buildProcessFlowFromTable();
    lib[m_current_recipe_name.toStdString()] = {{"ProcessFlow", flow}};
    saveRecipeLibrary(lib);
    loadRecipeLibrary();
}

void MainWindow::detectCurrentRecipe()
{
    m_current_recipe_name.clear();
    QFile cur("./config/process.json");
    if (!cur.open(QIODevice::ReadOnly)) return;
    QByteArray craw = cur.readAll();
    cur.close();
    QFile libf("./config/process_library.json");
    if (!libf.open(QIODevice::ReadOnly)) return;
    QByteArray lraw = libf.readAll();
    libf.close();
    try {
        auto curj = nlohmann::ordered_json::parse(craw.toStdString());
        auto lib = nlohmann::ordered_json::parse(lraw.toStdString());
        for (auto it = lib.begin(); it != lib.end(); ++it)
        {
            if (it.value() == curj)
            {
                m_current_recipe_name = QString::fromStdString(it.key());
                return;
            }
        }
    } catch (...) {}
}
