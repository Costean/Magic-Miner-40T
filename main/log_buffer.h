#ifndef LOG_BUFFER_H_
#define LOG_BUFFER_H_

#include <stddef.h>
#include <stdint.h>

#define LOG_BUFFER_MAX_SEGMENTS 4

typedef struct {
    uint32_t boot_id;
    uint64_t start_pos;
    int64_t  boot_epoch_s;   /* UTC epoch when this boot started (0 if clock never synced during this boot) */
} log_boot_segment_t;

void log_buffer_init(void);
uint64_t log_buffer_get_total_written(void);
uint64_t log_buffer_get_stdout_dropped_bytes(void);
void log_buffer_update_clock(int64_t now_utc_s, int64_t uptime_ms);
size_t log_buffer_get_boot_segments(log_boot_segment_t *out, size_t max_out);

/**
 * @param abs_pos Pointer to a 64-bit absolute track position. 
 * @param dest Destination memory.
 * @param max_len Max chunk size to extract.
 * @return Bytes read into dest.
 */
size_t log_buffer_read_absolute(uint64_t *abs_pos, char *dest, size_t max_len);

#endif /* LOG_BUFFER_H_ */
