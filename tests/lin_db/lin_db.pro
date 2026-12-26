TARGET = lin_db_test
include(../common.pri)

# LinDb: what the LIN drivers and the frame defaults dialog get out of an LDF.
SOURCES += \
    LinDbTest.cpp \
    $$SRC_DIR/db/model/LinDb.cpp \
    $$SRC_DIR/db/model/LinFrame.cpp \
    $$SRC_DIR/db/model/LinSignal.cpp
