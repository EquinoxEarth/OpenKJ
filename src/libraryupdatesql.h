#pragma once

namespace okj::librarySql {

// Queue moves use zero-based positions. Preserve playback order for ties.
inline constexpr char compactQueue[] = R"SQL(
    WITH remaining AS (
        SELECT qsongid, ROW_NUMBER() OVER (ORDER BY position, qsongid) - 1 AS newPosition
        FROM queueSongs WHERE singer IS :singer
    )
    UPDATE queueSongs SET position = remaining.newPosition FROM remaining
    WHERE queueSongs.qsongid = remaining.qsongid AND queueSongs.position IS NOT remaining.newPosition
)SQL";

// Playback updates every row for a singer/path. Keep both histories separate on conflict.
inline constexpr char relinkHistory[] = R"SQL(
    UPDATE historySongs SET filepath = :newpath
    WHERE id IN (
        SELECT source.id FROM historySongs AS source
        WHERE source.filepath = :oldpath
          AND NOT EXISTS (
              SELECT 1 FROM historySongs AS destination
              WHERE destination.filepath = :newpath AND destination.historySinger = source.historySinger
          )
    )
)SQL";

inline constexpr char remainingHistory[] = "SELECT 1 FROM historySongs WHERE filepath = :oldpath LIMIT 1";

} // namespace okj::librarySql
