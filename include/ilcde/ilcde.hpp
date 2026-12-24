/*
 * File: include/ilcde/ilcde.hpp
 * Purpose:
 *   Public umbrella header for consumers of the ILCDE C++17 library
 *   (`find_package(ilcde REQUIRED)` -> `target_link_libraries(... ilcde::ilcde_core)`).
 */

#ifndef ILCDE_PUBLIC_UMBRELLA_HPP
#define ILCDE_PUBLIC_UMBRELLA_HPP

#include "core/binary_format.hpp"
#include "core/deduplicator.hpp"
#include "core/engine.hpp"
#include "core/input_handler.hpp"
#include "core/ir_serializer.hpp"
#include "core/log_record.hpp"
#include "core/lz77.hpp"
#include "core/preprocessor.hpp"
#include "core/streaming_processor.hpp"
#include "core/types.hpp"
#include "core/version.hpp"

#include "ds/dynamic_array.hpp"
#include "ds/hash_table.hpp"
#include "ds/linked_list.hpp"
#include "ds/merge_sort.hpp"
#include "ds/queue.hpp"
#include "ds/stack.hpp"

#endif  // ILCDE_PUBLIC_UMBRELLA_HPP
