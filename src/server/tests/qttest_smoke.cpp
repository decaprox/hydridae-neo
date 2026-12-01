#include <QString>
#include <QtTest/QtTest>

class ServerQtTestSmoke : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void test_target_is_wired_to_its_module()
    {
        QCOMPARE(QString::fromLatin1(HY_TEST_MODULE), QStringLiteral("server"));
    }
};

QTEST_GUILESS_MAIN(ServerQtTestSmoke)
#include "qttest_smoke.moc"
