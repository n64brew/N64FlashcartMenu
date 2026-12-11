/**
 * @file flashcart_utils.c
 * @brief Flashcart utility functions implementation
 * @ingroup flashcart
 */

#include <libdragon.h>

#include "flashcart_utils.h"
#include "utils/fs.h"
#include "utils/utils.h"

/**
 * @brief Perform a DMA read operation from the PI (Peripheral Interface).
 * 
 * @param src Source address.
 * @param dst Destination address.
 * @param length Length of data to read.
 */
void pi_dma_read_data (void *src, void *dst, size_t length) {
    data_cache_hit_writeback_invalidate(dst, length);
    dma_read_async(dst, PhysicalAddr(src), length);
    dma_wait();
}

/**
 * @brief Perform a DMA write operation to the PI (Peripheral Interface).
 * 
 * @param src Source address.
 * @param dst Destination address.
 * @param length Length of data to write.
 */
void pi_dma_write_data (void *src, void *dst, size_t length) {
    assert((((uint32_t) (src)) & 0x07) == 0);
    assert((((uint32_t) (dst)) & 0x01) == 0);
    assert((length & 1) == 0);

    data_cache_hit_writeback(src, length);
    dma_write_raw_async(src, PhysicalAddr(dst), length);
    dma_wait();
}

bool flashcart_load_dfs_file (
    char *path,
    uint32_t destination,
    uint32_t capacity,
    flashcart_progress_callback_t *progress
) {
    if (!path || strncmp(path, "rom:/", 5) != 0) return false;

    char *dfs_path = strip_fs_prefix(path);
    int file_size = dfs_rom_size(dfs_path);
    pi_addr_t source = dfs_rom_addr(dfs_path);
    if (file_size <= 0 || source == 0 || (uint64_t)file_size > capacity ||
        (source & 1) || (file_size & 1)) {
        return false;
    }

    uint8_t scratch[KiB(4)] __attribute__((aligned(8)));
    uint32_t remaining = (uint32_t)file_size;
    pi_addr_t physical_source = PhysicalAddr((void *)source);
    pi_addr_t physical_destination = PhysicalAddr((void *)destination);
    // The DFS source can live in the same cart ROM window. Copy away from the
    // overlap so unread bytes are not destroyed by earlier writes.
    bool copy_backwards = physical_destination > physical_source;
    while (remaining > 0) {
        uint32_t chunk = remaining < sizeof(scratch) ? remaining : sizeof(scratch);
        chunk &= ~1u;
        if (chunk == 0) return false;
        uint32_t offset = copy_backwards
            ? remaining - chunk
            : (uint32_t)file_size - remaining;

        pi_dma_read_data((void *)(physical_source + offset), scratch, chunk);
        pi_dma_write_data(scratch, (void *)(physical_destination + offset), chunk);
        remaining -= chunk;
        if (progress) progress(((uint32_t)file_size - remaining) / (float)file_size);
    }
    return true;
}

/**
 * @brief Align the file size to the SD sector size to prevent partial sector load.
 * 
 * @param fil Pointer to the file object.
 */
void fatfs_fix_file_size (FIL *fil) {
    // HACK: Align file size to the SD sector size to prevent FatFs from doing partial sector load.
    //       We are relying on direct transfer from SD to SDRAM without CPU intervention.
    //       Sending some extra bytes isn't an issue here.
    fil->obj.objsize = ALIGN(f_size(fil), FS_SECTOR_SIZE);
}

/**
 * @brief Get the file sectors in the FAT filesystem.
 * 
 * @param path Path to the file.
 * @param address Pointer to store the address of the file sectors.
 * @param type The type of address (memory or PI).
 * @param max_sectors Maximum number of sectors.
 * @return true if an error occurred, false otherwise.
 */
bool fatfs_get_file_sectors (char *path, uint32_t *address, address_type_t type, uint32_t max_sectors) {
    FATFS *fs;
    FIL fil;
    bool error = false;

    if (f_open(&fil, strip_fs_prefix(path), FA_READ) != FR_OK) {
        return true;
    }

    fatfs_fix_file_size(&fil);

    fs = fil.obj.fs;

    uint32_t sector_count = MIN(f_size(&fil) / FS_SECTOR_SIZE, max_sectors);

    for (uint32_t file_sector = 0; file_sector < sector_count; file_sector += fs->csize) {
        if ((f_lseek(&fil, (file_sector * FS_SECTOR_SIZE) + (FS_SECTOR_SIZE / 2))) != FR_OK) {
            error = true;
            break;
        }

        uint32_t cluster = fil.clust;

        if ((cluster < 2) || (cluster >= fs->n_fatent)) {
            error = true;
            break;
        }

        uint32_t cluster_sector = (fs->database + ((LBA_t) (fs->csize) * (cluster - 2)));

        for (uint32_t i = 0; i < fs->csize; i++) {
            uint32_t sector = (cluster_sector + i);

            if ((file_sector + i) >= sector_count) {
                break;
            }

            switch (type) {
                case ADDRESS_TYPE_MEM:
                    *address = sector;
                    break;

                case ADDRESS_TYPE_PI:
                    io_write((uint32_t) (address), sector);
                    break;
            }

            address++;
        }
    }

    if (f_close(&fil) != FR_OK) {
        error = true;
    }

    return error;
}

bool flashcart_read_rom_bytes (uint32_t rom_base, uint32_t rom_capacity, uint32_t offset, void *data, uint32_t data_size) {
    if (!data || data_size == 0 || offset > rom_capacity || data_size > rom_capacity - offset) {
        return false;
    }

    uint8_t *destination = data;
    while (data_size > 0) {
        uint32_t cart_parity = (rom_base + offset) & 1u;
        uint32_t ram_parity = (uint32_t)destination & 1u;
        if (cart_parity == ram_parity) {
            uint32_t chunk = data_size > KiB(4) ? KiB(4) : data_size;
            pi_dma_read_data((void *)(rom_base + offset), destination, chunk);
            destination += chunk;
            offset += chunk;
            data_size -= chunk;
            continue;
        }

        uint32_t word_offset = offset & ~3u;
        pi_addr_t address = PhysicalAddr((void *)(rom_base + word_offset));
        uint32_t word = io_read(address);
        uint32_t lane = offset - word_offset;
        *destination++ = (uint8_t)(word >> ((3 - lane) * 8));
        offset++;
        data_size--;
    }

    return true;
}

bool flashcart_overwrite_rom_bytes (uint32_t rom_base, uint32_t rom_capacity, uint32_t offset, const void *data, uint32_t data_size) {
    if (!data || data_size == 0 || offset > rom_capacity || data_size > rom_capacity - offset) {
        return false;
    }

    const uint8_t *source = data;
    uint8_t bounce[KiB(4)] __attribute__((aligned(8)));
    uint8_t verify[sizeof(bounce)] __attribute__((aligned(8)));

    while (data_size > 0) {
        if ((((rom_base + offset) & 1u) == 0) && data_size > 1) {
            uint32_t chunk = data_size > sizeof(bounce) ? sizeof(bounce) : data_size;
            chunk &= ~1u;
            if ((uint32_t)source & 7u) {
                memcpy(bounce, source, chunk);
                pi_dma_write_data(bounce, (void *)(rom_base + offset), chunk);
            } else {
                pi_dma_write_data((void *)source, (void *)(rom_base + offset), chunk);
            }
            pi_dma_read_data((void *)(rom_base + offset), verify, chunk);
            if (memcmp(verify, source, chunk) != 0) return false;
            source += chunk;
            offset += chunk;
            data_size -= chunk;
            continue;
        }

        uint32_t word_offset = offset & ~3u;
        pi_addr_t address = PhysicalAddr((void *)(rom_base + word_offset));
        uint32_t word = io_read(address);
        uint32_t lane = offset - word_offset;
        uint32_t shift = (3 - lane) * 8;
        word = (word & ~(0xFFu << shift)) | ((uint32_t)*source << shift);
        io_write(address, word);
        dma_wait();
        if (io_read(address) != word) {
            return false;
        }
        source++;
        offset++;
        data_size--;
    }

    return true;
}
