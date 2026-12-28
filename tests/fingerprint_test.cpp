// tests/fingerprint_test.cpp — Backend.Fingerprint (T-50).

#include "backend/fingerprint.h"
#include "backend/store.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <string>
#include <vector>

using namespace kagami::analysis;
using namespace kagami::backend;

namespace analysis = kagami::analysis;

namespace {

analysis::Defect makeDefect() {
  analysis::Defect defect;
  defect.id = "df-run";
  defect.checker.id = "KGM-NUL-001";
  defect.checker.name = "FORWARD_NULL";
  defect.function = "geo::Circle::draw";
  defect.location.file = "src/a.c";
  defect.location.line = 10;
  defect.location.column = 4;

  analysis::DefectEvent first;
  first.seq = 1;
  first.kind = "deref";
  first.symbol = "geo::Circle::draw::buf";
  first.value = "null";
  first.condition = "p == 0";
  first.hasTaken = true;
  first.taken = true;
  first.loc.file = "src/a.c";
  first.loc.line = 10;
  first.loc.column = 4;

  analysis::DefectEvent second;
  second.seq = 2;
  second.kind = "assign";
  second.symbol = "geo::Circle::draw::other";
  second.value = "0";
  second.loc.file = "src/a.c";
  second.loc.line = 11;
  second.loc.column = 8;

  defect.events = {first, second};
  return defect;
}

void shiftLocations(analysis::Defect& defect, int delta) {
  defect.location.line += delta;
  defect.location.column += delta;
  for (analysis::DefectEvent& event : defect.events) {
    event.seq += delta;
    event.loc.line += delta;
    event.loc.column += delta;
  }
}

} // namespace

TEST(BackendFingerprint, Sha1KnownVectors) {
  EXPECT_EQ(sha1Hex(""), "da39a3ee5e6b4b0d3255bfef95601890afd80709");
  EXPECT_EQ(sha1Hex("abc"), "a9993e364706816aba3e25717850c26c9cd0d89d");
}

TEST(BackendFingerprint, Determinism) {
  std::string expected;
  for (int i = 0; i < 10; ++i) {
    auto defect = makeDefect();
    shiftLocations(defect, i);
    computeFingerprint(defect);
    ASSERT_EQ(defect.fingerprint.size(), 40u);
    if (i == 0) {
      expected = defect.fingerprint;
    } else {
      EXPECT_EQ(defect.fingerprint, expected);
    }
  }
}

// Scheme v2: the causal events are an ordered trace (R16).
TEST(BackendFingerprint, EventOrderMatters) {
  auto a = makeDefect();
  auto b = a;
  std::reverse(b.events.begin(), b.events.end());
  EXPECT_NE(fingerprintOf(a), fingerprintOf(b));
}

TEST(BackendFingerprint, LocationShiftStable) {
  auto a = makeDefect();
  auto b = a;
  shiftLocations(b, 1000);
  EXPECT_EQ(fingerprintOf(a), fingerprintOf(b)); // ADR D4: no absolute loc
}

// Scheme v2: the file is part of the identity (two same-named statics).
TEST(BackendFingerprint, FileChangeChanges) {
  auto a = makeDefect();
  auto b = a;
  b.location.file = "other.c";
  EXPECT_NE(fingerprintOf(a), fingerprintOf(b));
}

TEST(BackendFingerprint, ContentChangeChanges) {
  auto a = makeDefect();
  auto b = a;
  b.events[0].value = "changed";
  EXPECT_NE(fingerprintOf(a), fingerprintOf(b));
}

TEST(BackendFingerprint, CheckerChangeChanges) {
  auto a = makeDefect();
  auto b = a;
  b.checker.id = "KGM-INT-001";
  EXPECT_NE(fingerprintOf(a), fingerprintOf(b));
}

TEST(BackendFingerprint, NotesTaxonomyIgnored) {
  auto a = makeDefect();
  auto b = a;
  b.id = "df-other";
  b.notes = {"different"};
  b.taxonomy.cwe = {999};
  b.integrity = 1;
  b.impact = Impact::Low;
  b.state = DefectState::Fixed;
  b.checker.name = "OTHER";
  EXPECT_EQ(fingerprintOf(a), fingerprintOf(b));
}

TEST(BackendFingerprint, StoreFingerprintRoundTrip) {
  Store store;
  ASSERT_TRUE(store.open()) << store.error;
  auto defect = makeDefect();
  computeFingerprint(defect);
  const std::string expected = defect.fingerprint;
  ASSERT_TRUE(store.ensureSnapshot("snap-1")) << store.error;
  ASSERT_TRUE(store.insertDefect(defect, "snap-1")) << store.error;
  auto rows = store.listDefects();
  ASSERT_EQ(rows.size(), 1u) << store.error;
  EXPECT_EQ(rows[0].fingerprint, expected);

  auto shifted = defect;
  shiftLocations(shifted, 50);
  computeFingerprint(shifted);
  EXPECT_EQ(shifted.fingerprint, expected);
}
