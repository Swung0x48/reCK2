// The particles in flight and what an emitter remembers between two runs of its block. The emitter itself is made by the
// block's callback for a load (reck2/own/address_values.hpp); this goes into it afterwards. How many random numbers a
// frame draws depends on it, so it is state even when nobody looks.
#pragma once

#include <string>

#include "reck2/own/byte_stream.hpp"

class CKContext;

namespace snapshot {

void write_particle_systems(CKContext &ck, reck2::own::ByteWriter &out);
// Why not; empty: done.
std::string read_particle_systems(CKContext &ck, reck2::own::ByteReader in);

}  // namespace snapshot
