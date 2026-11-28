#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include <QMainWindow>
#include <QStackedWidget>

class TopBar;
class SideBar;
class ServerClient;

class MainWindow : public QMainWindow{
    Q_OBJECT
public:
    explicit MainWindow(QWidget* parent = nullptr);
private:
    TopBar* topbar;
    SideBar* sidebar;
    QStackedWidget* stackedWidget;
    ServerClient* serverClient;
};

#endif // MAINWINDOW_H