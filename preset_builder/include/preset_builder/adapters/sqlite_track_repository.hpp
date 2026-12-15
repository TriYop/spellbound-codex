#pragma once

#include "preset_builder/adapters/database.hpp"
#include "preset_builder/ports/track_repository.hpp"

namespace pb {

class SqliteTrackRepository : public TrackRepository {
public:
    explicit SqliteTrackRepository(Database& db);

    std::optional<Track> find(const TrackId& id) const override;
    std::optional<Track> findByPath(const std::string& path) const override;
    std::vector<Track>   search(const TrackFilter& filter) const override;
    std::vector<Track>   findByMetadata(const std::string& title,
                                        const std::string& artist) const override;
    bool                 existsByBasenameAndSize(const std::string& basename,
                                                 int64_t size) const override;
    void                 save(const Track& track) override;
    std::vector<Track>   listNeedingReanalysis() const override;
    void                 updateAnalysis(const TrackId& id, const TrackAnalysis& analysis,
                                        double durationSec, Codec codec) override;
    void                 remove(const TrackId& id) override;

private:
    Database& db_;
};

} // namespace pb
