#include <QTest>

#include "../src/param.hpp"

using T = Param::Type;

class TestParam : public QObject {
  Q_OBJECT
private slots:
  void textRoundTrip()
  {
    for (double v : {0.1, 20.0, 1e-6, 0.123456789012345, -0.0285, 1e300}) QCOMPARE(fromText(toText(v), T::Double).toDouble(), v);
    QCOMPARE(toText(20.0), "20.0");
    QCOMPARE(fromText("9223372036854775807", T::Int).toLongLong(), 9223372036854775807LL);
    QVERIFY(!fromText("1.5", T::Int).isValid());
    QVERIFY(!fromText("", T::Double).isValid());
    const QVariantList names{"a", "b, c", "say \"hi\"", "", " x "};
    QCOMPARE(fromText(toText(names), T::StringArray).toList(), names);
    QCOMPARE(fromText("1, 2.5", T::DoubleArray).toList(), (QVariantList{1.0, 2.5}));
    QVERIFY(!fromText("1, x", T::DoubleArray).isValid());
    QCOMPARE(fromText(" ", T::IntArray), QVariant(QVariantList{}));
    QVERIFY(!fromText("\"open", T::StringArray).isValid());
  }

  void guessedRangeHoldsTheValue()
  {
    for (double v : {0.0, 0.05, 0.15, 1.0, 254.0, -1.8, 1e-6}) {
      const auto r = guessRange({.type = T::Double, .value = v});
      QVERIFY(r && r->min <= v && v <= r->max && r->step > 0 && !r->declared);
    }
    QCOMPARE(guessRange({.type = T::Double, .value = 0.15})->max, 0.5);
    QCOMPARE(guessRange({.type = T::Int, .value = 3})->step, 1.0);
    QVERIFY(!guessRange({.type = T::Int, .value = qlonglong(1) << 40}));
    QVERIFY(!guessRange({.type = T::String, .value = "x"}));
  }
};

QTEST_GUILESS_MAIN(TestParam)
#include "test_param.moc"
