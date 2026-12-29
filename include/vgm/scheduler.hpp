// SPDX-License-Identifier: MIT
#pragma once
#include <vgm/format.hpp>
#include <map>
namespace vgm {
struct DataBank {
    struct Range {
        size_t offset, length;
    };
    std::vector<uint8_t> bytes;
    std::vector<Range> blocks;
};
struct Step {
    Time time;
    std::optional<TypedOperation> write;
    bool eos{}, stream{};
};
// Borrows an immutable probe result. nullopt repeats a present loop indefinitely.
class Scheduler {
  public:
    explicit Scheduler(const Song& song, std::optional<uint64_t> repeats = 0)
        : song_(song), remaining_(repeats) {}
    const DataBank& bank(size_t id) const { return banks_.at(id); }
    uint64_t file_tick() const { return now_.tick - loop_offset_; }
    bool done() const { return index_ == song_.commands.size(); }
    // Advance cores to the returned time before applying its optional write.
    // The horizon is inclusive. Stream deadlines are merged internally.
    // A returned memory view expires at the next call or scheduler destruction.
    Result<Step> next(Time horizon);

  private:
    const Song& song_;
    std::optional<uint64_t> remaining_;
    size_t index_{}, same_{};
    Time now_{}, due_{};
    bool repeated_{};
    uint64_t loop_offset_{};
    uint32_t sync_phase_{};
    size_t dac_offset_{};
    struct Dac {
        const Stream* target{};
        const Command* start{};
        uint32_t frequency{}, phase{};
        Time due{};
        uint8_t bank{}, step{}, base{};
        size_t offset{}, count{}, remaining{}, loop_offset{}, loop_count{};
        bool reverse{}, loop{};
    };
    std::map<uint8_t, Dac> streams_;
    uint64_t writes_{};
    std::optional<TypedOperation> pending_;
    Status control(const Command&, const Stream&);
    Result<Step> emit(Dac&);
    std::array<DataBank, 9> banks_{};
    std::vector<uint8_t> expanded_rom_;
    std::array<std::array<const Block*, 3>, 2> tables_{};
    Status block(const Command&, const Block&, Step&);
};
} // namespace vgm
