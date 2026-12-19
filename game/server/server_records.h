#pragma once

#include <initializer_list>
#include <sstream>
#include <string>
#include <string_view>

#include "game/server/map_library.h"
#include "game/server/moderation.h"
#include "game/server/report_store.h"

namespace game {
// Replay an in-memory volume record without granting a role, changing any
// live store, opening a file or needing a filename derived from the bytes.
inline void check_server_records(std::string_view input) {
    std::istringstream stream{std::string(input)};
    for (const auto parse :
         {BanStore::valid_records, WordFilter::valid_words, ReportStore::valid_roles,
          ReportStore::valid_reports, MapLibrary::valid_record}) {
        parse(stream);
        stream.clear();
        stream.seekg(0);
    }
}
}  // namespace game
