// Loading layer files: include expansion, cycle detection, located parsing.
#ifndef PROTOBLAME_SRC_LAYERS_H_
#define PROTOBLAME_SRC_LAYERS_H_

#include <memory>
#include <string>
#include <vector>

#include "google/protobuf/descriptor.h"
#include "google/protobuf/message.h"
#include "google/protobuf/text_format.h"
#include "src/diagnostic.h"

namespace protoblame {

// One `#include "path"` line in a layer file.
struct IncludeDirective {
  std::string target;    // as written
  std::string resolved;  // normalised path relative to the working directory
  SourceLoc loc;
  int to_file = -1;    // index into LayerStack::files(), -1 if missing
  bool cycle = false;  // edge closes an include cycle
};

// A layer file as read from disk.
struct LayerFile {
  std::string path;  // display path (normalised, relative as given)
  FilePath ref;      // interned `path`, for SourceLocs
  std::string text;
  std::vector<IncludeDirective> includes;
  std::string proto_message;  // from a "# proto-message: X" header, if any
  bool loaded = false;        // file was readable

  // Byte offset of the start of each line.
  std::vector<size_t> line_starts;
  // Converts a 0-based (line, tab-expanded column) to a byte offset.
  size_t Offset(int line, int col) const;
};

// A parsed layer, in merge order.
struct Layer {
  int file = -1;  // index into LayerStack::files()
  std::unique_ptr<google::protobuf::Message> message;
  std::unique_ptr<google::protobuf::TextFormat::ParseInfoTree> tree;
};

// Reads layer files and expands includes into a merge-ordered stack.
//
// Order: for a file F with includes I1..In, the stack is
// expand(I1) .. expand(In), F -- includes are bases that F overrides. A file
// that was already placed (diamond) is not placed again. A cycle is reported
// as an error and the closing edge is skipped.
class LayerStack {
 public:
  // Reads and orders the files reachable from `roots`. Does not parse.
  // Returns false if any file is unreadable or an include cycle exists.
  bool Read(const std::vector<std::string>& roots,
            std::vector<Diagnostic>* diags);

  // Parses every ordered file as `type`. Returns false on parse errors.
  bool Parse(const google::protobuf::Descriptor* type,
             google::protobuf::MessageFactory* factory,
             std::vector<Diagnostic>* diags);

  const std::vector<LayerFile>& files() const { return files_; }
  const std::vector<Layer>& layers() const { return layers_; }
  // Merge order as file indices.
  const std::vector<int>& order() const { return order_; }
  // Paths of the include cycles found, each as a list of file indices with
  // the first file repeated at the end.
  const std::vector<std::vector<int>>& cycles() const { return cycles_; }

  const LayerFile& file_of(const Layer& l) const { return files_[l.file]; }

 private:
  int AddFile(const std::string& path);
  void Visit(int file, std::vector<int>* stack, std::vector<Diagnostic>* diags);

  std::vector<LayerFile> files_;
  std::vector<int> order_;
  std::vector<int> state_;  // 0 = new, 1 = in progress, 2 = done
  std::vector<std::vector<int>> cycles_;
  std::vector<Layer> layers_;
};

// Returns the 1-based source location of each element of repeated field
// `field` as recorded in `tree` (the tree of the message that holds the
// field). Handles the short list syntax "f: [a, b]", for which the parser
// records only one location for all elements.
std::vector<SourceLoc> ElementLocations(
    const google::protobuf::TextFormat::ParseInfoTree* tree,
    const google::protobuf::FieldDescriptor* field, int count,
    const LayerFile& file);

// Location of a singular field.
SourceLoc FieldLoc(const google::protobuf::TextFormat::ParseInfoTree* tree,
                   const google::protobuf::FieldDescriptor* field,
                   const LayerFile& file);

}  // namespace protoblame

#endif  // PROTOBLAME_SRC_LAYERS_H_
