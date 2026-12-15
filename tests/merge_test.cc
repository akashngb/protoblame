// Merge semantics and provenance, plus the differential test against
// Message::MergeFrom.
#include "src/merge.h"

#include <memory>
#include <random>

#include "google/protobuf/text_format.h"
#include "google/protobuf/util/message_differencer.h"
#include "gtest/gtest.h"
#include "src/annotate.h"
#include "src/resolve.h"
#include "tests/test_util.h"

namespace protoblame {
namespace {

namespace gp = google::protobuf;
using testing_util::MakeTempDir;
using testing_util::WriteFile;

class MergeTest : public ::testing::Test {
 protected:
  void SetUp() override { schema_ = testing_util::LoadRobotSchema(); }

  // Writes each text as a layer file and resolves them in order.
  void Resolve(const std::vector<std::string>& texts) {
    dir_ = MakeTempDir(
        ::testing::UnitTest::GetInstance()->current_test_info()->name());
    std::vector<std::string> files;
    for (size_t i = 0; i < texts.size(); ++i) {
      files.push_back(
          WriteFile(dir_, "l" + std::to_string(i) + ".pb.txt", texts[i]));
    }
    res_ = std::make_unique<Resolution>();
    std::vector<Diagnostic> diags;
    bool ok = res_->Resolve(schema_.get(), "demo.Robot", files, &diags);
    for (const auto& d : diags) ADD_FAILURE() << FormatDiagnostic(d);
    ASSERT_TRUE(ok);
  }

  // "l<i>.pb.txt:line:col" for the winner of `path`.
  std::string Where(const std::string& path) {
    const Record* r = res_->index().Find(path);
    if (r == nullptr) return "<none>";
    return Short(r->winner().loc);
  }
  std::string Short(const SourceLoc& l) {
    return l.ToString().substr(dir_.size() + 1);
  }
  std::vector<std::string> History(const std::string& path) {
    std::vector<std::string> out;
    const Record* r = res_->index().Find(path);
    if (r == nullptr) {
      auto cleared = res_->index().ClearedSubtree(path);
      if (cleared.empty() || cleared[0].first != path) return out;
      r = cleared[0].second;
    }
    for (const Event& e : r->history) {
      out.push_back(std::string(EventKindName(e.kind)) + " " + e.value + " @" +
                    Short(e.loc));
    }
    return out;
  }

  std::unique_ptr<SchemaLoader> schema_;
  std::unique_ptr<Resolution> res_;
  std::string dir_;
};

TEST_F(MergeTest, ScalarOverrideKeepsChain) {
  Resolve({"planner { max_speed: 1 }\n", "version: 3\n",
           "planner {\n  max_speed: 2\n}\n"});
  EXPECT_EQ(History("planner.max_speed"),
            (std::vector<std::string>{"set 1 @l0.pb.txt:1:11",
                                      "set 2 @l2.pb.txt:2:3"}));
  EXPECT_EQ(Where("version"), "l1.pb.txt:1:1");
}

TEST_F(MergeTest, RepeatedAppendsWithMergedIndices) {
  Resolve({"planner { tags: \"a\" lanes { id: \"x\" } }\n",
           "planner { tags: [\"b\", \"c\"] lanes { id: \"y\" } }\n"});
  EXPECT_EQ(Where("planner.tags[0]"), "l0.pb.txt:1:11");
  EXPECT_EQ(Where("planner.tags[1]"), "l1.pb.txt:1:18");
  EXPECT_EQ(Where("planner.tags[2]"), "l1.pb.txt:1:23");
  EXPECT_EQ(Where("planner.lanes[1].id"), "l1.pb.txt:1:36");
}

TEST_F(MergeTest, MapEntryIsReplacedNotMerged) {
  Resolve({"planner { gains { key: \"lat\" value { kp: 1 ki: 2 } } }\n",
           "planner { gains { key: \"lat\" value { kp: 3 } } }\n"});
  EXPECT_EQ(History("planner.gains[\"lat\"].kp"),
            (std::vector<std::string>{"set 1 @l0.pb.txt:1:38",
                                      "set 3 @l1.pb.txt:1:38"}));
  // ki was dropped by the replacement, exactly like MergeFrom.
  EXPECT_EQ(res_->index().Find("planner.gains[\"lat\"].ki"), nullptr);
  auto h = History("planner.gains[\"lat\"].ki");
  ASSERT_EQ(h.size(), 2u);
  EXPECT_EQ(h[1], "cleared  @l1.pb.txt:1:11");
}

TEST_F(MergeTest, ScalarMapValueOverride) {
  Resolve({"planner { limits { key: \"a\" value: 1 } }\n",
           "planner { limits { key: \"a\" value: 2 } limits { key: \"b\" "
           "value: 5 } }\n"});
  EXPECT_EQ(History("planner.limits[\"a\"]"),
            (std::vector<std::string>{"set 1 @l0.pb.txt:1:29",
                                      "set 2 @l1.pb.txt:1:29"}));
  EXPECT_EQ(Where("planner.limits[\"b\"]"), "l1.pb.txt:1:58");
}

TEST_F(MergeTest, OneofSwitchClearsOldMember) {
  Resolve({"planner { manual { joystick_scale: 0.5 } }\n",
           "planner { auto { horizon: 3 } }\n"});
  EXPECT_EQ(res_->index().Find("planner.manual.joystick_scale"), nullptr);
  auto cleared = res_->index().ClearedSubtree("planner.manual");
  ASSERT_EQ(cleared.size(), 1u);
  const Event& last = cleared[0].second->winner();
  EXPECT_EQ(last.kind, EventKind::kCleared);
  EXPECT_EQ(last.reason, "oneof 'drive' switched to 'auto'");
  EXPECT_EQ(Short(last.loc), "l1.pb.txt:1:11");
  EXPECT_EQ(Where("planner.auto.horizon"), "l1.pb.txt:1:18");
}

TEST_F(MergeTest, ExpandedAnyIsTrackedAndReplaced) {
  Resolve(
      {"planner { plugin { [type.googleapis.com/demo.Camera] { fps: 30 sensor: "
       "\"a\" } } }\n",
       "planner {\n  plugin {\n    [type.googleapis.com/demo.Camera] {\n      "
       "fps: 60\n    }\n  }\n}\n"});
  const std::string p = "planner.plugin.[type.googleapis.com/demo.Camera]";
  EXPECT_EQ(History(p + ".fps"),
            (std::vector<std::string>{"set 30 @l0.pb.txt:1:56",
                                      "set 60 @l1.pb.txt:4:7"}));
  // Any is replaced as a unit by MergeFrom: sensor is gone.
  EXPECT_EQ(res_->index().Find(p + ".sensor"), nullptr);
  EXPECT_EQ(res_->index().ClearedSubtree(p + ".sensor").size(), 1u);
}

TEST_F(MergeTest, ExtensionsUseParenthesisedPath) {
  Resolve({"[demo.priority]: 1\n", "[demo.priority]: 2\n"});
  EXPECT_EQ(History("(demo.priority)"),
            (std::vector<std::string>{"set 1 @l0.pb.txt:1:1",
                                      "set 2 @l1.pb.txt:1:1"}));
}

TEST_F(MergeTest, EmptyMessageRecordsPresence) {
  Resolve({"planner { }\n"});
  EXPECT_EQ(History("planner"),
            (std::vector<std::string>{"presence {} @l0.pb.txt:1:1"}));
}

// ---------------------------------------------------------------------------
// Differential test: random layer stacks, engine vs MergeFrom chain.

class RandomFiller {
 public:
  RandomFiller(uint32_t seed, gp::MessageFactory* factory)
      : rng_(seed), factory_(factory) {}

  void Fill(gp::Message* m, int depth) {
    const gp::Descriptor* d = m->GetDescriptor();
    const gp::Reflection* r = m->GetReflection();
    std::vector<const gp::FieldDescriptor*> fields;
    for (int i = 0; i < d->field_count(); ++i) fields.push_back(d->field(i));
    if (d->full_name() == "demo.Robot") {
      fields.push_back(d->file()->pool()->FindExtensionByName("demo.priority"));
    }
    for (const auto* f : fields) {
      if (!Coin(0.45)) continue;
      if (f->is_map()) {
        int n = Int(0, 3);
        for (int i = 0; i < n; ++i) {
          gp::Message* e = r->AddMessage(m, f, factory_);
          const auto* er = e->GetReflection();
          er->SetString(e, f->message_type()->map_key(),
                        std::string(1, static_cast<char>('a' + Int(0, 2))));
          const auto* vf = f->message_type()->map_value();
          if (vf->cpp_type() == gp::FieldDescriptor::CPPTYPE_MESSAGE) {
            if (Coin(0.8)) Fill(er->MutableMessage(e, vf, factory_), depth + 1);
          } else {
            SetScalar(e, vf);
          }
        }
      } else if (f->is_repeated()) {
        int n = Int(0, 3);
        for (int i = 0; i < n; ++i) {
          if (f->cpp_type() == gp::FieldDescriptor::CPPTYPE_MESSAGE) {
            Fill(r->AddMessage(m, f, factory_), depth + 1);
          } else {
            AddScalar(m, f);
          }
        }
      } else if (f->cpp_type() == gp::FieldDescriptor::CPPTYPE_MESSAGE) {
        if (depth > 4) continue;
        gp::Message* sub = r->MutableMessage(m, f, factory_);
        if (IsAnyType(f->message_type())) {
          const char* types[] = {"demo.Camera", "demo.Lane"};
          const auto* inner_d =
              d->file()->pool()->FindMessageTypeByName(types[Int(0, 1)]);
          std::unique_ptr<gp::Message> inner(
              factory_->GetPrototype(inner_d)->New());
          Fill(inner.get(), depth + 1);
          const auto* ad = sub->GetDescriptor();
          sub->GetReflection()->SetString(
              sub, ad->FindFieldByNumber(1),
              "type.googleapis.com/" + std::string(inner_d->full_name()));
          sub->GetReflection()->SetString(sub, ad->FindFieldByNumber(2),
                                          inner->SerializeAsString());
        } else {
          Fill(sub, depth + 1);
        }
      } else {
        SetScalar(m, f);
      }
    }
  }

 private:
  bool Coin(double p) {
    return std::uniform_real_distribution<>(0, 1)(rng_) < p;
  }
  int Int(int lo, int hi) {
    return std::uniform_int_distribution<>(lo, hi)(rng_);
  }

  void SetScalar(gp::Message* m, const gp::FieldDescriptor* f) {
    const auto* r = m->GetReflection();
    int v = Int(0, 3);  // small domain => frequent redundant overrides
    switch (f->cpp_type()) {
      case gp::FieldDescriptor::CPPTYPE_INT32:
        r->SetInt32(m, f, v);
        break;
      case gp::FieldDescriptor::CPPTYPE_DOUBLE:
        r->SetDouble(m, f, v * 0.5);
        break;
      case gp::FieldDescriptor::CPPTYPE_STRING:
        r->SetString(m, f, "s" + std::to_string(v));
        break;
      case gp::FieldDescriptor::CPPTYPE_ENUM:
        r->SetEnumValue(m, f, v % 3);
        break;
      default:
        break;
    }
  }
  void AddScalar(gp::Message* m, const gp::FieldDescriptor* f) {
    const auto* r = m->GetReflection();
    int v = Int(0, 3);
    if (f->cpp_type() == gp::FieldDescriptor::CPPTYPE_STRING) {
      r->AddString(m, f, "t" + std::to_string(v));
    }
  }

  std::mt19937 rng_;
  gp::MessageFactory* factory_;
};

std::string DebugDump(const std::vector<std::string>& texts,
                      const gp::Message& expected) {
  std::string out;
  for (size_t i = 0; i < texts.size(); ++i) {
    out += "--- layer " + std::to_string(i) + "\n" + texts[i];
  }
  std::string e;
  gp::TextFormat::PrintToString(expected, &e);
  return out + "--- MergeFrom result\n" + e;
}

TEST_F(MergeTest, DifferentialAgainstMergeFrom) {
  const gp::Descriptor* robot = schema_->FindMessage("demo.Robot");
  gp::TextFormat::Printer printer;
  printer.SetExpandAny(true);
  int compared = 0;
  for (uint32_t seed = 1; seed <= 300; ++seed) {
    RandomFiller filler(seed, schema_->factory());
    int nlayers = 1 + static_cast<int>(seed % 6);
    std::vector<std::string> texts;
    for (int i = 0; i < nlayers; ++i) {
      std::unique_ptr<gp::Message> m(
          schema_->factory()->GetPrototype(robot)->New());
      filler.Fill(m.get(), 0);
      std::string text;
      ASSERT_TRUE(printer.PrintToString(*m, &text));
      texts.push_back(text);
    }
    Resolve(texts);
    if (HasFatalFailure()) return;

    // Oracle: MergeFrom over the same parsed layers.
    std::unique_ptr<gp::Message> expected(
        schema_->factory()->GetPrototype(robot)->New());
    for (const Layer& l : res_->stack().layers())
      expected->MergeFrom(*l.message);
    // A parsed DynamicMessage keeps duplicate map keys from one file in its
    // repeated view, and MergeFrom copies them; apply "last key wins".
    DedupeMapKeys(expected.get());

    std::string report;
    gp::util::MessageDifferencer diff;
    diff.ReportDifferencesToString(&report);
    EXPECT_TRUE(diff.Compare(*expected, *res_->merged()))
        << "seed " << seed << "\n"
        << report << DebugDump(texts, *expected);

    // Every leaf of the result is attributed, and annotated output
    // re-parses to the same message.
    std::string annotated =
        PrintConfig(*res_->merged(), &res_->index(), schema_->factory());
    std::unique_ptr<gp::Message> reparsed(
        schema_->factory()->GetPrototype(robot)->New());
    ASSERT_TRUE(gp::TextFormat::ParseFromString(annotated, reparsed.get()))
        << annotated;
    EXPECT_TRUE(gp::util::MessageDifferencer::Equals(*expected, *reparsed))
        << "seed " << seed;
    // Lines without annotations are exactly structural lines ("x {", "}",
    // map "key:"), which carry no value of their own.
    for (size_t s = 0, e; s < annotated.size(); s = e + 1) {
      e = annotated.find('\n', s);
      std::string line = annotated.substr(s, e - s);
      bool annotated_line = line.find("# <- ") != std::string::npos;
      bool is_struct = line.back() == '{' ||
                       line.find_first_not_of(' ') == line.find('}') ||
                       line.find("key: ") == line.find_first_not_of(' ');
      if (!annotated_line) {
        EXPECT_TRUE(is_struct)
            << "unattributed line: '" << line << "' seed " << seed;
      }
    }
    ++compared;
  }
  EXPECT_EQ(compared, 300);
}

TEST_F(MergeTest, FixtureStackMatchesMergeFrom) {
  res_ = std::make_unique<Resolution>();
  std::vector<Diagnostic> diags;
  ASSERT_TRUE(
      res_->Resolve(schema_.get(), "", {"testdata/basic/prod.pb.txt"}, &diags));
  std::unique_ptr<gp::Message> expected(res_->merged()->New());
  for (const Layer& l : res_->stack().layers()) expected->MergeFrom(*l.message);
  DedupeMapKeys(expected.get());
  EXPECT_TRUE(gp::util::MessageDifferencer::Equals(*expected, *res_->merged()));
  EXPECT_EQ(res_->num_layers(), 3);
}

}  // namespace
}  // namespace protoblame

namespace protoblame {
namespace {

// FieldValueText's fast path must match TextFormat byte-for-byte.
TEST(FieldValueTextTest, MatchesTextFormatPrinter) {
  auto schema = testing_util::LoadRobotSchema();
  std::vector<Diagnostic> diags;
  std::string dir = testing_util::MakeTempDir("fvt");
  std::string proto = testing_util::WriteFile(dir, "v.proto", R"(
syntax = "proto3";
package v;
enum E { E0 = 0; E1 = 1; }
message V {
  repeated double d = 1; repeated float f = 2; repeated int32 i32 = 3;
  repeated int64 i64 = 4; repeated uint32 u32 = 5; repeated uint64 u64 = 6;
  repeated bool b = 7; repeated string s = 8; repeated bytes y = 9;
  repeated E e = 10; double sd = 11; string ss = 12; E se = 13;
}
)");
  SchemaLoader loader({dir});
  ASSERT_TRUE(loader.Load({"v.proto"}, &diags));
  const auto* d = loader.FindMessage("v.V");
  std::unique_ptr<gp::Message> m(loader.factory()->GetPrototype(d)->New());
  ASSERT_TRUE(gp::TextFormat::ParseFromString(R"(
d: [0, -0, 1.5, 1e300, -2.5e-300, inf, -inf, nan, 0.1, 123456789.123]
f: [0, 1.5, 3.4e38, -inf, nan, 0.1]
i32: [0, -2147483648, 2147483647]
i64: [-9223372036854775808, 9223372036854775807]
u32: [4294967295] u64: [18446744073709551615]
b: [true, false]
s: ["", "plain", "quote\"back\\slash", "tab\tnl\n", "\001\377", "日本"]
y: ["\000\001binary"]
e: [E0, E1, 7]
sd: 2.25 ss: "x" se: E1
)",
                                              m.get()));
  for (int i = 0; i < d->field_count(); ++i) {
    const auto* f = d->field(i);
    int n = f->is_repeated() ? m->GetReflection()->FieldSize(*m, f) : 1;
    for (int k = 0; k < n; ++k) {
      int idx = f->is_repeated() ? k : -1;
      std::string expected;
      gp::TextFormat::PrintFieldValueToString(*m, f, idx, &expected);
      EXPECT_EQ(FieldValueText(*m, f, idx), expected)
          << f->name() << "[" << k << "]";
    }
  }
}

}  // namespace
}  // namespace protoblame
