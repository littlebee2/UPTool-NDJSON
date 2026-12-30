#ifndef SI3933MODULE_H
#define SI3933MODULE_H

#include <QWidget>

class SerialLink;
class QJsonObject;
class QComboBox;
class QPushButton;
class QLabel;
class QSpinBox;
class QPlainTextEdit;
class QTextEdit;

/* 模块 2: SI3933 配置(profile 切换 + 解码阈值规则) */
class Si3933Module : public QWidget
{
    Q_OBJECT
public:
    explicit Si3933Module(SerialLink *link, QWidget *parent = nullptr);

private slots:
    void onQueryProfile();
    void onApplyProfile();
    void onQueryRule();
    void onApplyRule();
    void onDefaultRule();
    void onEvFrame(const QJsonObject &obj);       /* 只显示 ev=lf 的 data 数据部分 */
    void onClearData();

private:
    void buildUi();
    bool ensureConnected();
    void showResult(const QJsonObject &r, const QString &action);
    void applyRuleToUi(const QJsonObject &r);

    SerialLink *m_link;
    QComboBox  *m_profileCombo;
    QPushButton *m_profileBtn;
    QLabel     *m_profileState;
    QSpinBox   *m_b0min, *m_b0max, *m_b1min, *m_b1max, *m_idle, *m_minbits;
    QLabel     *m_ruleState;
    QPlainTextEdit *m_dataView;                   /* SI3933 解码数据（只显示 data） */
    QTextEdit  *m_info;
};

#endif // SI3933MODULE_H
