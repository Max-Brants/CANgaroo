/*
  Copyright (c) 2026 Schildkroet

  This file is part of cangaroo.

  cangaroo is free software: you can redistribute it and/or modify
  it under the terms of the GNU General Public License as published by
  the Free Software Foundation, either version 2 of the License, or
  (at your option) any later version.

  cangaroo is distributed in the hope that it will be useful,
  but WITHOUT ANY WARRANTY; without even the implied warranty of
  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
  GNU General Public License for more details.

  You should have received a copy of the GNU General Public License
  along with cangaroo.  If not, see <http://www.gnu.org/licenses/>.
*/

// LinDb: schedule tables and start payloads. The expected values are worked out
// by hand from the LDF below and LIN 2.2A: a slot without a frame of its own
// keeps its time (2.4), unused bits are recessive (2.3.3), byte arrays are sent
// first byte first (2.2.3).

#include <QFile>
#include <QTemporaryDir>
#include <QtTest>

#include "db/model/LinDb.h"
#include "db/model/LinFrame.h"
#include "db/model/LinSignal.h"

namespace
{

const char k_ldf[] = R"(LIN_description_file;
LIN_protocol_version = "2.1";
LIN_language_version = "2.1";
LIN_speed = 19.2 kbps;

Nodes {
    Master: M, 5 ms, 0.1 ms ;
    Slaves: A, B ;
}

Signals {
    Level:   8, 0x4B, M, A;
    Mode:    2, 1, M, A;
    Middle:  4, 0, M, A;
    Text:   32, {0x11, 0x22, 0x33, 0x44}, M, A;
    AState:  8, 0, A, M;
    BState:  8, 0, B, M;
}

Frames {
    Cmd:     0x10, M, 2 { Level, 0; Mode, 8; }
    Gap:     0x11, M, 2 { Middle, 6; }
    TextCmd: 0x12, M, 4 { Text, 0; }
    AFrame:  0x20, A, 2 { AState, 8; }
    BFrame:  0x21, B, 2 { BState, 8; }
}

Sporadic_frames {
    Rare: Gap, TextCmd;
}

Event_triggered_frames {
    AnyState: Resolve, 0x30, AFrame, BFrame;
}

Schedule_tables {
    Normal {
        AssignNAD { A } delay 40 ms;
        Cmd delay 10 ms;
        MasterReq delay 15 ms;
        SlaveResp delay 20 ms;
        AFrame delay 7.5 ms;
        SlaveResp delay 7.5 ms;
        BFrame delay 300 ms;
    }
    Events {
        AnyState delay 10 ms;
        Rare delay 20 ms;
        SlaveResp delay 5 ms;
    }
    DiagOnly {
        MasterReq delay 10 ms;
        SlaveResp delay 10 ms;
    }
    Resolve {
        AFrame delay 10 ms;
        BFrame delay 10 ms;
    }
    Long {
        Cmd delay 70 s;
    }
}
)";

QByteArray hex(const char *text)
{
    return QByteArray::fromHex(text);
}

} // namespace

class LinDbTest : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void slotsWithoutFrameKeepTheirTime();
    void resolvesEventTriggeredFrames();
    void diagnosticOnlyTableHasNoEntries();
    void clampsDelayToModelRange();
    void initialData_data();
    void initialData();
    void startPayloadPrefersFrameDefaults();
    void insertRawValueLeavesOtherBits();

private:
    QTemporaryDir _dir;
    LinDb _db;
};

void LinDbTest::initTestCase()
{
    const QString path = _dir.filePath("test.ldf");
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write(k_ldf);
    f.close();
    QVERIFY2(_db.loadFile(path), qPrintable(_db.lastError()));
}

void LinDbTest::slotsWithoutFrameKeepTheirTime()
{
    const auto e = _db.scheduleTableEntries(0);
    QCOMPARE(e.size(), 3);
    QCOMPARE(e[0].frameName, QStringLiteral("Cmd"));
    QCOMPARE(int(e[0].delayMs), 10 + 15 + 20);
    QCOMPARE(e[1].frameName, QStringLiteral("AFrame"));
    QCOMPARE(int(e[1].delayMs), 15);       // 7.5 + 7.5
    QCOMPARE(e[2].frameName, QStringLiteral("BFrame"));
    QCOMPARE(int(e[2].delayMs), 300 + 40); // the table wraps to AssignNAD
}

void LinDbTest::resolvesEventTriggeredFrames()
{
    const auto e = _db.scheduleTableEntries(1);
    QCOMPARE(e.size(), 3);
    QCOMPARE(int(e[0].frameId), 0x30);
    QCOMPARE(int(e[0].dlc), 2);
    QVERIFY(!e[0].isMasterPublisher);
    QVERIFY(e[0].publisherName.isEmpty());
    QVERIFY(!e[0].isSporadic);

    QCOMPARE(int(e[1].frameId), 0x11);
    QCOMPARE(int(e[2].frameId), 0x12);
    QVERIFY(e[1].isSporadic && e[2].isSporadic);
    QCOMPARE(int(e[2].delayMs), 25);
}

void LinDbTest::diagnosticOnlyTableHasNoEntries()
{
    QCOMPARE(_db.scheduleTableNames().value(2), QStringLiteral("DiagOnly"));
    QVERIFY(_db.scheduleTableEntries(2).isEmpty());
}

void LinDbTest::clampsDelayToModelRange()
{
    QCOMPARE(int(_db.scheduleTableEntries(4).value(0).delayMs), 65535);
}

void LinDbTest::initialData_data()
{
    QTest::addColumn<int>("id");
    QTest::addColumn<QByteArray>("expected");
    QTest::newRow("unused high bits") << 0x10 << hex("4BFD"); // reported in issue #28
    QTest::newRow("across bytes")     << 0x11 << hex("3FFC"); // bits 6..9 are 0
    QTest::newRow("byte array")       << 0x12 << hex("11223344");
    QTest::newRow("unused first byte") << 0x20 << hex("FF00");
}

void LinDbTest::initialData()
{
    QFETCH(int, id);
    QFETCH(QByteArray, expected);
    QCOMPARE(_db.frameById(static_cast<uint8_t>(id))->initialData(), expected);
}

void LinDbTest::startPayloadPrefersFrameDefaults()
{
    QCOMPARE(_db.startPayload(0x10, {}), hex("4BFD"));
    QCOMPARE(_db.startPayload(0x10, {{0x10, hex("0000")}}), hex("0000"));
    QCOMPARE(_db.startPayload(0x10, {{0x10, hex("AA")}}), hex("AAFD"));
    QCOMPARE(_db.startPayload(0x10, {{0x10, hex("AABBCC")}}), hex("AABB"));
    QCOMPARE(_db.startPayload(0x3F, {}), QByteArray());
}

void LinDbTest::insertRawValueLeavesOtherBits()
{
    const LinSignal *middle = _db.frameById(0x11)->findSignal(QStringLiteral("Middle"));
    uint8_t data[2] = {0x00, 0xFF};
    middle->insertRawValue(data, 0x5);     // bit 6 = 1, 7 = 0, 8 = 1, 9 = 0
    QCOMPARE(int(data[0]), 0x40);
    QCOMPARE(int(data[1]), 0xFD);
}

QTEST_APPLESS_MAIN(LinDbTest)

#include "LinDbTest.moc"
