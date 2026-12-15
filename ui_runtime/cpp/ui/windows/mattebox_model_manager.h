// MatteBox：模型管理窗口（第 27 轮从主窗口拆出来）。
//
// 主窗口只管壳（导航 + 标题栏 + 五页 + 模板演示），模型管理是另一个
// 窗口的另一件事：列出全部模型、下载、进度、停止下载。
// 一个文件只干一件事，主窗口不再同时背着模型管理的几百行。

#pragma once

class MatteboxBridgeClient;
class QWidget;

QWidget *buildModelManagerBody(MatteboxBridgeClient *bridge, QWidget *host);
