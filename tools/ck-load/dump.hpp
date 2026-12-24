// What the CK API shows of a context's scripts, as text (docs/spec/load-dump.md).
#pragma once

#include <filesystem>
#include <map>
#include <memory>
#include <ostream>
#include <string>
#include <vector>

#include "CKAll.h"

namespace ck_load {

// Every prototype there is, by guid.
std::vector<CKBehaviorPrototype*> all_prototypes();

// Block functions under the prototype that brings them; of several with the same function the first.
using Functions = std::map<CKBEHAVIORFCT, CKBehaviorPrototype*>;
Functions functions_of(const std::vector<CKBehaviorPrototype*>& prototypes);

// The objects by number, then the lists the managers keep.
void dump_objects(CKContext& context, const Functions& functions, std::ostream& out);
void dump_world(CKContext& context, std::ostream& out);
// What Save writes of every script object, for `file`, which is being saved, and without a file: the words of the chunks.
void dump_chunks(CKContext& context, CKFile& file, std::ostream& out);
// The numbers the next new objects get. Makes objects: the last thing done with a context.
void dump_next_numbers(CKContext& context, std::ostream& out);

// What a player writes of its world between two frames, to a file of its own: the objects and the lists; `last`: also the
// next numbers. False: it was not written whole.
bool dump_file(CKContext& context, const std::filesystem::path& path, bool last);

// The links that leave a port, in the order the script phase takes them. The API has no such question, so there is one
// answer per set of script classes: links_ck2.cpp for the other implementation's.
std::vector<CKBehaviorLink*> links_of(CKBehaviorIO& port);

// What runs a script that is a function, while the caller holds it: the other implementation does it itself
// (links_ck2.cpp).
std::shared_ptr<void> run_functions(CKContext& context);

// Frames over objects made for them (frames.cpp).
void run_frames(CKContext& context, std::ostream& out);

// Takes the scripts' state, changes all of it and puts it back (own/engine_snapshot.hpp); writes sizes and times. False:
// it did not come back. Only with reCK2's classes (snapshots.cpp).
bool check_snapshots(CKContext& context, std::ostream& out);

// Chunks of shapes that no file has, loaded into new objects (old_shapes.cpp). Writes what each Load answers.
void load_old_shapes(CKContext& context, std::ostream& out);

std::string text(const char* s);          // in quotes, one line
std::string guid(CKGUID g);
std::string name(CKBehaviorPrototype* prototype);  // guid and name; "none"

}  // namespace ck_load
