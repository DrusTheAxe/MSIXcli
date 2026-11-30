// Copyright (C) Howard Kapustein. All rights reserved.
// Licensed under the MIT License. See LICENSE in the project root for license information.

#pragma once

#include <cstdint>

/// ZIP file format, per https://pkware.cachefly.net/webdocs/casestudies/APPNOTE.TXT
namespace zip
{
// Forward declarations
struct local_file_header;
struct data_descriptor;
struct central_directory_header;
struct zip64_end_of_central_directory_record;
struct zip64_end_of_central_directory_locator;
struct end_of_central_directory_record;

// Fixed-size fields only, in little-endian byte order (APPNOTE 6.3.10).
#pragma pack(push, 1)

enum class general_purpose_bit_flag : std::uint16_t
{
    is_encrypted                          = 0x0001,

    // if compression_method = Imploding (6)
    sliding_8k_dictionary                 = 0x0002, // clear = 4k sliding dictionary
    encoded_using_3_shannon_fanno_trees   = 0x0004, // clear = 2 Shannon-Fanno tress

    // if compression_method = Deflating (8 or 9)
    compression_option_normal             = 0x0000,
    compression_option_maximum            = 0x0002,
    compression_option_fast               = 0x0004,
    compression_option_super_fast         = 0x0006,
    compression_option_mask               = 0x0006,

    // if compression_method = LZMA (14)
    end_of_stream_marker_is_present       = 0x0002, // clear = no end-of-stream (EOS) marker. Caller must know compressed data size to extract

    local_header_fields_are_zeroed        = 0x0008, // set = crc-32, compressize size and uncompressed-size are zero; actual values in data description immediately following compressed data

    // if compression_method = 8
    enhanced_deflating                    = 0x0010,

    compressed_patch_data                 = 0x0020,
    strong_encryption                     = 0x0040,
    reserved_bit_7                        = 0x0080,
    reserved_bit_8                        = 0x0100,
    reserved_bit_9                        = 0x0200,
    reserved_bit_10                       = 0x0400,
    language_encoding                     = 0x0800, // set = filename and comment fields MUST be UTF-8
    pkware_enhanced_compression           = 0x1000, // set = filename and comment fields MUST be UTF-8
    strong_encryption_local_header_masked = 0x2000,
    pkware_alternate_streams              = 0x4000,
    reserved_bit_15                       = 0x8000,

};
DEFINE_ENUM_FLAG_OPERATORS(general_purpose_bit_flag)

enum class compression_method : std::uint16_t
{
    stored                                  = 0,    // The file is stored (no compression)
    shrunk                                  = 1,    // The file is Shrunk
    reduce_compression_factor_1             = 2,    // The file is Reduced with compression factor 1
    reduce_compression_factor_2             = 3,    // The file is Reduced with compression factor 2
    reduce_compression_factor_3             = 4,    // The file is Reduced with compression factor 3
    reduce_compression_factor_4             = 5,    // The file is Reduced with compression factor 4
    implode                                 = 6,    // The file is Imploded
    tokenize                                = 7,    // Reserved for Tokenizing compression algorithm
    deflate                                 = 8,    // The file is Deflated
    deflate64                               = 9,    // Enhanced Deflating using Deflate64(tm)
    pkware_data_compression_library_implode = 10,   // PKWARE Data Compression Library Imploding (old IBM TERSE)
    ibm_terse_old                           = 10,   // PKWARE Data Compression Library Imploding (old IBM TERSE)
    reserved_by_pkware_11                   = 11,   // Reserved by PKWARE
    bzip2                                   = 12,   // File is compressed using BZIP2 algorithm
    reserved_by_pkware_13                   = 13,   // Reserved by PKWARE
    lzma                                    = 14,   // LZMA
    reserved_by_pkware_15                   = 15,   // Reserved by PKWARE
    ibm_z_os_cmpsc                          = 16,   // IBM z/OS CMPSC Compression
    reserved_by_pkware_17                   = 17,   // Reserved by PKWARE
    ibm_terse_new                           = 18,   // File is compressed using IBM TERSE (new)
    ibm_lz77_z_architecture                 = 19,   // IBM LZ77 z Architecture
    deprecated_20                           = 20,   // deprecated (use method 93 for zstd)
    zstd                                    = 93,   // Zstandard (zstd) Compression
    mp3                                     = 94,   // MP3 Compression
    xz                                      = 95,   // XZ Compression
    jpeg                                    = 96,   // JPEG variant
    wavpack                                 = 97,   // WavPack compressed data
    ppmd_version_i_rev_1                    = 98,   // PPMd version I, Rev 1
    ae_x_encryption_marker                  = 99,   // AE-x encryption marker (see APPENDIX E)
};

constexpr std::uint32_t compressed_size_is_extra_field{ 0xFFFFFFFF };
constexpr std::uint32_t uncompressed_size_is_extra_field{ 0xFFFFFFFF };

constexpr std::uint32_t max_total_filename_plus_extra_field__plus_file_comment_lengths{ 65535 };
constexpr std::uint32_t filename_length_if_input_from_stdin{ 0 };

// 4.3.7. Followed by file_name_length bytes, then extra_field_length bytes.
struct local_file_header
{
    std::uint32_t local_file_header_signature; // 0x04034b50
    std::uint16_t version_needed_to_extract;
    std::uint16_t general_purpose_bit_flag;
    std::uint16_t compression_method;
    std::uint16_t last_mod_file_time;
    std::uint16_t last_mod_file_date;
    std::uint32_t crc32;
    std::uint32_t compressed_size;
    std::uint32_t uncompressed_size;
    std::uint16_t file_name_length;
    std::uint16_t extra_field_length;
};
static_assert(sizeof(local_file_header) == 30);
constexpr std::uint32_t local_file_header_signature{ 0x04034b50 };

// 4.3.9. May be preceded by the optional 0x08074b50 signature.
// ZIP64 descriptors instead use 64-bit compressed and uncompressed sizes.
struct data_descriptor
{
    std::uint32_t crc32;
    std::uint32_t compressed_size;
    std::uint32_t uncompressed_size;
};
static_assert(sizeof(data_descriptor) == 12);
constexpr std::uint32_t data_descriptor_signature{ 0x08074b50 };

constexpr std::uint16_t host_system_
0 - MS-DOS and OS/2 (FAT / VFAT / FAT32 file systems)
1 - Amiga
2 - OpenVMS
3 - UNIX
4 - VM/CMS
5 - Atari ST
6 - OS/2 H.P.F.S.
7 - Macintosh
8 - Z-System
9 - CP/M
10 - Windows NTFS
11 - MVS (OS/390 - Z/OS)
12 - VSE
13 - Acorn Risc
14 - VFAT
15 - alternate MVS
16 - BeOS
17 - Tandem
18 - OS/400

inline std::uint16_t zip_spec_version_from_version_made_by(const std::uint16_t version_made_by)
{
    return version_made_by & 0x00FF;
}

inline std::uint16_t zip_spec_major_version_from_version_made_by(const std::uint16_t version_made_by)
{
    return zip_spec_version_from_version_made_by(version_made_by) / 10;
}

inline std::uint16_t zip_spec_minor_version_from_version_made_by(const std::uint16_t version_made_by)
{
    return zip_spec_version_from_version_made_by(version_made_by) % 10;
}

/// If archive is ZIP64 and disk_number_start is this value
/// the actual value is in ZIP64 extended information extra field.
constexpr std::uint16_t disk_number_start_is_extra_field{ 0xFFFF };

// 4.3.12. Followed by file name, extra field, and file comment bytes,
// whose lengths are given below; strings are not null-terminated.
struct central_directory_header
{
    std::uint32_t central_file_header_signature; // 0x02014b50
    std::uint16_t version_made_by;
    std::uint16_t version_needed_to_extract;
    std::uint16_t general_purpose_bit_flag;
    std::uint16_t compression_method;
    std::uint16_t last_mod_file_time;
    std::uint16_t last_mod_file_date;
    std::uint32_t crc32;
    std::uint32_t compressed_size;
    std::uint32_t uncompressed_size;
    std::uint16_t file_name_length;
    std::uint16_t extra_field_length;
    std::uint16_t file_comment_length;
    std::uint16_t disk_number_start;
    std::uint16_t internal_file_attributes;
    std::uint32_t external_file_attributes;
    std::uint32_t relative_offset_of_local_header;

    inline std::uint16_t zip_spec_version() const
    {
        return zip_spec_version_from_version_made_by(version_made_by);
    }
};
static_assert(sizeof(central_directory_header) == 46);
constexpr std::uint32_t central_directory_header_signature{ 0x02014b50 };

// 4.3.14, version 1. Followed by the ZIP64 extensible data sector.
// The size field excludes the leading signature and size field (12 bytes).
struct zip64_end_of_central_directory_record
{
    std::uint32_t zip64_end_of_central_dir_signature; // 0x06064b50
    std::uint64_t size_of_zip64_end_of_central_directory_record;
    std::uint16_t version_made_by;
    std::uint16_t version_needed_to_extract;
    std::uint32_t number_of_this_disk;
    std::uint32_t number_of_the_disk_with_the_start_of_the_central_directory;
    std::uint64_t total_number_of_entries_in_the_central_directory_on_this_disk;
    std::uint64_t total_number_of_entries_in_the_central_directory;
    std::uint64_t size_of_the_central_directory;
    std::uint64_t offset_of_start_of_central_directory_with_respect_to_the_starting_disk_number;

    inline std::uint16_t zip_spec_version() const
    {
        return zip_spec_version_from_version_made_by(version_made_by);
    }
};
static_assert(sizeof(zip64_end_of_central_directory_record) == 56);
constexpr std::uint32_t zip64_end_of_central_directory_record_signature{ 0x06064b50 };

// 4.3.15.
struct zip64_end_of_central_directory_locator
{
    std::uint32_t zip64_end_of_central_dir_locator_signature; // 0x07064b50
    std::uint32_t number_of_the_disk_with_the_start_of_the_zip64_end_of_central_directory;
    std::uint64_t relative_offset_of_the_zip64_end_of_central_directory_record;
    std::uint32_t total_number_of_disks;
};
static_assert(sizeof(zip64_end_of_central_directory_locator) == 20);
constexpr std::uint32_t zip64_end_of_central_directory_locator_signature{ 0x07064b50 };

// 4.3.16. Followed by zip_file_comment_length bytes (not null-terminated).
struct end_of_central_directory_record
{
    std::uint32_t end_of_central_dir_signature; // 0x06054b50
    std::uint16_t number_of_this_disk;
    std::uint16_t number_of_the_disk_with_the_start_of_the_central_directory;
    std::uint16_t total_number_of_entries_in_the_central_directory_on_this_disk;
    std::uint16_t total_number_of_entries_in_the_central_directory;
    std::uint32_t size_of_the_central_directory;
    std::uint32_t offset_of_start_of_central_directory_with_respect_to_the_starting_disk_number;
    std::uint16_t zip_file_comment_length;
};
static_assert(sizeof(end_of_central_directory_record) == 22);
constexpr std::uint32_t end_of_central_directory_record_signature{ 0x06054b50 };

#pragma pack(pop)
}
