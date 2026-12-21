// 独立示例：浮层与反馈 · Menu / Popover / Toast / Dialog / FileDialog
#include "ui_helpers.h"
#include "nakedui/widgets/loadingspinner.h"
#include "nakedui/widgets/inputdialog.h"
#include "nakedui/widgets/wizard.h"

#include <memory>
#include <string>
#include <vector>

using namespace nui;

namespace demo {
namespace {

Widget* makePopoverContent() {
    auto* content = new Widget();
    content->setLayout(std::unique_ptr<Layout>(new Layout(Layout::Vertical, Margins(0), 8)));

    auto* title = new Label("Popover · 任意控件", content);
    title->setBold(true);
    content->layout()->addWidget(title);

    auto* body = new Label("锚在按钮下方；边缘放不下会自动翻转，点外部或 Esc 关闭。", content);
    body->setWordWrap(true);
    body->setMuted(true);
    body->setFontSize(9);
    content->layout()->addWidget(body);

    auto* row = new Widget(content);
    row->setLayout(std::unique_ptr<Layout>(new Layout(Layout::Horizontal, Margins(0), 8)));
    auto* ok = new Button("知道了", row);
    ok->setVariant(ButtonVariant::Primary);
    ok->setFontSize(9);
    row->layout()->addWidget(ok);
    row->layout()->addStretch(1);
    content->layout()->addWidget(row);

    ok->clicked.connect([content]() {
        if (auto* p = dynamic_cast<Popover*>(content->parent())) p->dismiss();
    });

    content->setFixedSize(Size(content->dp(248), content->dp(100)));
    return content;
}

}   // namespace

Widget* makeOverlaysPage(Window* win) {
    auto* page = new Widget();
    auto* root = static_cast<Panel*>(nullptr);
    makeScrolledPage(page, &root, "浮层与反馈 · Menu / Popover / Toast / Dialog / FileDialog",
                     "浮层统一由窗口级浮层链管理：锚点靠近边缘自动翻转并夹紧；点外部或 Esc 关闭整条链。"
                     "菜单支持勾选项、禁用项、级联子菜单，内容超高时在上下方出现滚动箭头且不进滚动条。"
                     "可用下方“弹层形态”按钮在窗口内浮层与独立顶层弹出窗口之间切换（Menu / Popover / ComboBox / Ribbon 弹层 / 表格筛选 / Toast）。",
                     Margins(24, 4, 24, 64));
    Layout* lay = root->layout();

    // 弹层承载形态切换（库侧 Window::setPopupPanelMode）
    {
        Panel* card = addCard(root, lay, "弹出面板 · 承载形态",
                              "窗口内浮层：坐标限制在 owner 客户区；独立顶层窗口：真正的顶层 PopupWindow，"
                              "可越过 owner 边界显示并保留毛玻璃与开合缩放动画。Toast 在顶层形态下按卡片紧贴内容建窗。");
        Widget* row = addRow(card, card->layout(), 8);
        Layout* rl = row->layout();
        auto* state = new Label("当前：独立顶层窗口（默认）", row);
        state->setMuted(true);
        state->setFontSize(9);
        rl->addWidget(state);
        auto* toggle = new Button("切换到窗口内浮层", row);
        rl->addWidget(toggle);
        toggle->clicked.connect([win, toggle, state]() {
            const bool top = !win->usesTopLevelPopups();
            win->setPopupPanelMode(top ? Window::PopupPanelMode::TopLevel : Window::PopupPanelMode::Overlay);
            toggle->setText(top ? "切换到窗口内浮层" : "切换到独立顶层窗口");
            state->setText(top ? "当前：独立顶层窗口" : "当前：窗口内浮层");
        });
        rl->addStretch(1);
    }

    // 1. Menu / Popover / Toast
    {
        Panel* card = addCard(root, lay, "浮层 · Menu / Popover / Toast",
                              "菜单是自绘浮层（无原生菜单边框与阴影接缝）；Popover 可放任意控件；Toast 四种语气自动消失。");
        Widget* row = addRow(card, card->layout(), 8);
        Layout* rl = row->layout();
        auto* echo = new Label("选一个试试", row);
        echo->setMuted(true);
        echo->setFontSize(9);
        rl->addWidget(echo);

        auto* menuBtn = new Button("菜单（含子菜单/勾选）", row);
        rl->addWidget(menuBtn);
        menuBtn->clicked.connect([menuBtn, echo]() {
            std::vector<MenuItem> items = {
                MenuItem{"新建图签", 1},
                MenuItem{"打开…", 2},
                MenuItem{"", 0, true, true},
                MenuItem{"显示网格", 5, true, false, true},
                MenuItem{"吸附", 6, false, false, true},
                MenuItem{"导出", 3, true, false, false, {{"PNG", 31}, {"PDF", 32}, {"SVG", 33}}},
                MenuItem{"删除", 7, true, false, false},
                MenuItem{"关于", 4, true, false, true},
            };
            if (Menu* menu = Menu::popup(menuBtn, items, Placement::Below)) {
                menu->triggered.connect([echo](int id) { echo->setText("菜单选择 id=" + std::to_string(id)); });
            }
        });

        auto* topMenuBtn = new Button("独立顶层菜单（新）", row);
        rl->addWidget(topMenuBtn);
        topMenuBtn->clicked.connect([topMenuBtn, echo]() {
            std::vector<MenuItem> items = {
                MenuItem{"新建图签", 1},
                MenuItem{"打开…", 2},
                MenuItem{"", 0, true, true},
                MenuItem{"显示网格", 5, true, false, true},
                MenuItem{"吸附", 6, false, false, true},
                MenuItem{"导出", 3, true, false, false, {{"PNG", 31}, {"PDF", 32}, {"SVG", 33}}},
                MenuItem{"关于", 4, true, false, true},
            };
            if (Menu* menu = Menu::popupTopLevel(topMenuBtn, items, Placement::Below)) {
                menu->triggered.connect([echo](int id) { echo->setText("顶层菜单 id=" + std::to_string(id)); });
            }
        });

        auto* longMenuBtn = new Button("长菜单（滚动箭头）", row);
        rl->addWidget(longMenuBtn);
        longMenuBtn->clicked.connect([longMenuBtn, echo]() {
            std::vector<MenuItem> items;
            for (int i = 1; i <= 40; ++i) items.push_back(MenuItem{"导出预设 " + std::to_string(i), 300 + i});
            if (Menu* menu = Menu::popup(longMenuBtn, items, Placement::Below)) {
                menu->triggered.connect([echo](int id) { echo->setText("长菜单选择 id=" + std::to_string(id)); });
            }
        });

        auto* popoverBtn = new Button("Popover", row);
        rl->addWidget(popoverBtn);
        popoverBtn->clicked.connect([popoverBtn]() {
            if (Window* w = popoverBtn->window(); w && w->topOverlay()) {
                w->dismissAllOverlays();
                return;
            }
            Popover::popup(popoverBtn, makePopoverContent(), Placement::Below);
        });
        rl->addStretch(1);
        rl->addWidget(echo);

        Widget* toastRow = addRow(card, card->layout(), 8);
        Layout* tl = toastRow->layout();
        auto* caption = new Label("Toast", toastRow);
        caption->setMuted(true);
        caption->setFontSize(9);
        tl->addWidget(caption);
        auto addToast = [&](const char* text, ToastKind kind) {
            auto* b = new Button(text, toastRow);
            tl->addWidget(b);
            b->clicked.connect([win, text, kind, echo]() {
                Toast::show(win, std::string("示例提示：") + text, kind);
                echo->setText(std::string("Toast：") + text);
            });
        };
        addToast("信息", ToastKind::Info);
        addToast("成功", ToastKind::Success);
        addToast("警告", ToastKind::Warning);
        addToast("错误", ToastKind::Error);
        auto* screenTopBtn = new Button("屏幕顶部弹出（新）", toastRow);
        tl->addWidget(screenTopBtn);
        screenTopBtn->clicked.connect([win, echo]() {
            ToastOptions opt;
            opt.placement = ToastPlacement::ScreenTopCenter;
            opt.durationMs = 3200;
            Toast::success(win, "来自屏幕顶部的提示（独立顶层窗口）", opt);
            echo->setText("Toast：屏幕顶部弹出");
        });
        auto* clearBtn = new Button("清空", toastRow);
        tl->addWidget(clearBtn);
        clearBtn->clicked.connect([win, echo]() {
            Toast::clear(win);
            echo->setText("已清空 Toast");
        });
        tl->addStretch(1);

        // 弹出式通知 · Notification
        Panel* nCard = addCard(root, lay, "弹出式通知 · Notification",
                               "卡片式通知：标题、正文、状态图标、关闭按钮、操作按钮；默认屏幕右上角，"
                               "可常驻、可堆叠排队；入场由小放大、离场由大缩小（与 Toast 同款）。");
        Widget* nRow = addRow(nCard, nCard->layout(), 8);
        Layout* nl = nRow->layout();
        auto* nEcho = new Label("点击按钮发送弹出式通知", nRow);
        nEcho->setMuted(true);
        nEcho->setFontSize(9);
        nl->addWidget(nEcho);
        auto* nInfoBtn = new Button("信息通知", nRow);
        nl->addWidget(nInfoBtn);
        nInfoBtn->clicked.connect([win, nEcho]() {
            NotificationOptions opt;
            opt.title = "后台任务";
            opt.body = "图纸索引正在更新，完成后会显示结果。";
            opt.status = NotificationStatus::Info;
            opt.durationMs = 4200;
            Notification::show(win, std::move(opt));
            nEcho->setText("Notification：信息通知");
        });
        auto* nSuccessBtn = new Button("成功通知（带操作）", nRow);
        nl->addWidget(nSuccessBtn);
        nSuccessBtn->clicked.connect([win, nEcho]() {
            NotificationOptions opt;
            opt.id = "export-done";
            opt.title = "导出完成";
            opt.body = "已生成 12 个 PDF 文件与 3 份材料表。";
            opt.status = NotificationStatus::Success;
            opt.durationMs = 7000;
            opt.actions.push_back({"查看文件", [nEcho]() { nEcho->setText("Notification：点击了“查看文件”"); }, false});
            opt.actions.push_back({"打开目录", [nEcho]() { nEcho->setText("Notification：点击了“打开目录”"); }, true});
            Notification::show(win, std::move(opt));
            nEcho->setText("Notification：成功通知");
        });
        auto* nWarnBtn = new Button("警告通知", nRow);
        nl->addWidget(nWarnBtn);
        nWarnBtn->clicked.connect([win, nEcho]() {
            NotificationOptions opt;
            opt.title = "支架校核警告";
            opt.body = "3 处支吊架跨距超出建议值，请检查布置。";
            opt.status = NotificationStatus::Warning;
            opt.durationMs = 6000;
            Notification::show(win, std::move(opt));
            nEcho->setText("Notification：警告通知");
        });
        auto* nErrorBtn = new Button("错误通知（常驻）", nRow);
        nl->addWidget(nErrorBtn);
        nErrorBtn->clicked.connect([win, nEcho]() {
            NotificationOptions opt;
            opt.title = "保存失败";
            opt.body = "目标目录没有写入权限。";
            opt.status = NotificationStatus::Error;
            opt.durationMs = 0;
            Notification::show(win, std::move(opt));
            nEcho->setText("Notification：错误通知（常驻）");
        });
        auto* nClearBtn = new Button("关闭全部", nRow);
        nl->addWidget(nClearBtn);
        nClearBtn->clicked.connect([win, nEcho]() {
            Notification::dismissAll(win);
            nEcho->setText("Notification：已关闭全部");
        });
        nl->addStretch(1);
    }

    // 2. Dialog
    {
        Panel* card = addCard(root, lay, "对话框 · Dialog",
                              "支持内嵌浮层对话框、可调宽高与可滚动正文；按钮变体、默认按钮、Esc 关闭都可配置。");
        Widget* row = addRow(card, card->layout(), 8);
        Layout* rl = row->layout();
        auto* echo = new Label("对话框结果会回显在这里", row);
        echo->setMuted(true);
        echo->setFontSize(9);
        rl->addWidget(echo);   // 先占位，稍后调整位置

        auto* formBtn = new Button("表单对话框", row);
        rl->addWidget(formBtn);
        formBtn->clicked.connect([win, echo]() {
            auto* dialog = new Dialog(win, "新建绘图预设");
            dialog->setMessage("对话框是窗口级浮层：标题、卡片底、描边、投影都来自 OverlayStyle。");
            auto* form = new Widget();
            form->setLayout(std::unique_ptr<Layout>(new Layout(Layout::Vertical, Margins(0), 8)));
            auto* name = new LineEdit(form);
            name->setPlaceholder("预设名称");
            name->setText("二维绘图");
            form->layout()->addWidget(name);
            auto* snap = new Switch("开启对象捕捉", form);
            snap->setChecked(true);
            form->layout()->addWidget(snap);
            dialog->setContent(form);
            dialog->addButton("取消", ButtonVariant::Secondary);
            dialog->addButton("应用", ButtonVariant::Primary);
            dialog->setDefaultButton(1);
            dialog->finished.connect(echo->guard(), [echo, name, snap](int result) {
                if (result != 1) {
                    echo->setText("对话框：已取消");
                    return;
                }
                echo->setText("对话框：" + name->text() + (snap->isChecked() ? " · 捕捉开" : " · 捕捉关"));
            });
            dialog->open();
        });

        auto* confirmBtn = new Button("确认对话框", row);
        rl->addWidget(confirmBtn);
        confirmBtn->clicked.connect([win, echo]() {
            showConfirmDialog(win, "删除图元？", "这一操作会把选中的 3 个图元移出当前图纸。",
                              [echo]() { echo->setText("确认对话框：已确认删除"); });
            echo->setText("确认对话框：等待选择");
        });

        auto* messageBtn = new Button("提示对话框", row);
        rl->addWidget(messageBtn);
        messageBtn->clicked.connect([win, echo]() {
            MessageDialogOptions opt;
            opt.title = "计算完成";
            opt.message = "支架 S-03 的强度与挠度验算全部通过。\n最大应力比 0.72，最大挠度 4.1 mm。";
            opt.okText = "好的";
            showMessageDialog(win, opt);
            echo->setText("提示对话框：已打开");
        });

        auto* scrollBtn = new Button("可滚动长正文", row);
        rl->addWidget(scrollBtn);
        scrollBtn->clicked.connect([win, echo]() {
            auto* dialog = new Dialog(win, "变更说明（可调整大小）");
            auto* content = new Widget();
            content->setLayout(std::unique_ptr<Layout>(new Layout(Layout::Vertical, Margins(0), 6)));
            for (int i = 1; i <= 30; ++i) {
                auto* l = new Label("第 " + std::to_string(i) + " 条：变更说明内容示例，用于验证正文滚动与窗口缩放。", content);
                l->setWordWrap(true);
                content->layout()->addWidget(l);
            }
            dialog->setContent(content);
            dialog->setBodyScrollable(true);
            dialog->setWindowResizable(true);
            dialog->setBodyMinHeight(content->dp(220));
            dialog->addButton("关闭", ButtonVariant::Secondary);
            dialog->finished.connect(echo->guard(), [echo](int) { echo->setText("长正文对话框：已关闭"); });
            dialog->open();
        });
        rl->addStretch(1);
    }

    {
        auto* card = addCard(root, lay, "加载状态与表单",
                             "输入框会检查管道编号。向导支持返回修改，只有点击完成才更新下方记录。");
        auto* row = addRow(card, card->layout());
        auto* spinner = new LoadingSpinner(row);
        spinner->setFixedSize({card->dp(26), card->dp(26)});
        auto* toggle = new Button("开始加载", row);
        auto* edit = new Button("输入编号", row);
        auto* create = new Button("新建管道", row);
        row->layout()->addWidget(spinner);
        row->layout()->addWidget(toggle);
        row->layout()->addWidget(edit);
        row->layout()->addWidget(create);
        row->layout()->addStretch(1);
        auto* result = new Label("尚未创建管道", card);
        result->setMuted(true);
        card->layout()->addWidget(result);
        toggle->clicked.connect([toggle, spinner] {
            if (spinner->isRunning()) spinner->stop();
            else spinner->start();
            toggle->setText(spinner->isRunning() ? "停止加载" : "开始加载");
        });
        const auto validate = [](const std::string& id) {
            return id.size() > 2 && id.starts_with("P-") && id.find_first_not_of("0123456789", 2) == std::string::npos
                ? "" : "请输入 P- 和数字，例如 P-101";
        };
        edit->clicked.connect([win, result, validate] {
            auto* dialog = new InputDialog(win, "管道编号", "输入编号", "P-101");
            dialog->setValidator(validate);
            dialog->accepted.connect(result->guard(), [result](std::string id) { result->setText("管道编号 " + id); });
            dialog->open();
        });
        create->clicked.connect([win, result, validate] {
            auto* wizard = new Wizard(win, "新建管道");
            auto* id = new LineEdit;
            id->setText("P-101");
            auto* material = new ComboBox;
            for (const auto* text : {"碳钢", "不锈钢", "合金钢"}) material->addItem(text);
            material->setCurrentIndex(0);
            auto* summary = new Label;
            wizard->addPage("填写管道编号", id, [id, validate] { return validate(id->text()); });
            wizard->addPage("选择管材", material);
            wizard->addPage("核对管道信息", summary);
            wizard->currentChanged.connect([id, material, summary](int index) {
                if (index == 2) summary->setText(id->text() + " · " + material->currentText());
            });
            wizard->committed.connect(result->guard(), [result, summary] {
                result->setText("已创建 " + summary->text());
            });
            wizard->open();
        });
    }

    // 3. FileDialog 各模式
    {
        Panel* card = addCard(root, lay, "文件浏览对话框 · FileDialog",
                              "自绘文件对话框：左侧位置栏、面包屑可编辑路径、实时搜索框、半透明浮层滚动条、"
                              "右键常用操作横向排在底部工具栏；支持打开 / 多选 / 保存 / 选择目录与浮层模式。");
        Widget* row = addRow(card, card->layout(), 8);
        Layout* rl = row->layout();
        auto* echo = new Label("路径会回显在这里", row);
        echo->setMuted(true);
        echo->setFontSize(9);
        rl->addWidget(echo);

        auto* openBtn = new Button("打开文件", row);
        rl->addWidget(openBtn);
        openBtn->clicked.connect([row, echo]() {
            const std::string path = FileDialog::getOpenFileName(
                row, "打开文件", {}, "所有文件 (*.*);;文本文档 (*.txt *.md);;图片 (*.png *.jpg *.bmp)",
                FileDialog::CustomWindow);
            echo->setText(path.empty() ? "打开文件：已取消" : "打开文件：" + path);
        });

        auto* multiBtn = new Button("多选文件", row);
        rl->addWidget(multiBtn);
        multiBtn->clicked.connect([row, echo]() {
            const std::vector<std::string> paths = FileDialog::getOpenFileNames(
                row, "选择多个图纸", {}, "图纸 (*.pdf *.png *.dwg);;所有文件 (*.*)", FileDialog::CustomWindow);
            echo->setText(paths.empty() ? "多选文件：已取消"
                                        : "多选文件：共 " + std::to_string(paths.size()) + " 个");
        });

        auto* saveBtn = new Button("保存文件", row);
        rl->addWidget(saveBtn);
        saveBtn->clicked.connect([row, echo]() {
            const std::string path = FileDialog::getSaveFileName(
                row, "另存为", "A-101_管段平面图.pdf", "PDF 文档 (*.pdf);;所有文件 (*.*)", FileDialog::CustomWindow);
            echo->setText(path.empty() ? "保存文件：已取消" : "保存文件：" + path);
        });

        auto* dirBtn = new Button("选择目录", row);
        rl->addWidget(dirBtn);
        dirBtn->clicked.connect([row, echo]() {
            const std::string path = FileDialog::getExistingDirectory(row, "选择输出目录", {}, FileDialog::CustomWindow);
            echo->setText(path.empty() ? "选择目录：已取消" : "选择目录：" + path);
        });

        auto* overlayBtn = new Button("浮层模式（异步）", row);
        rl->addWidget(overlayBtn);
        overlayBtn->clicked.connect([win, echo]() {
            FileDialogOptions opt;
            opt.mode = FileDialogMode::OpenFile;
            opt.title = "浮层文件对话框";
            opt.rememberKey = "nakedui_demo_filedialog";
            opt.filters = {{"所有文件", {"*"}}, {"图纸", {"pdf", "png", "dwg"}}};
            opt.presentation = DialogPresentation::Overlay;
            showFileDialog(win, std::move(opt), [echo](std::vector<std::string> paths) {
                echo->setText(paths.empty() ? "浮层文件对话框：已取消" : "浮层文件对话框：" + paths.front());
            });
            echo->setText("浮层文件对话框：已打开");
        });
        rl->addStretch(1);
    }

    lay->addStretch(1);
    return page;
}

}   // namespace demo
