/*
 * File: web/app.js
 * Purpose:
 *   Standalone, zero-dependency JavaScript port of the C++17 ILCDE v1.0.0
 *   compression engine + interactive presentation UI controller.
 *
 * Key Guarantees:
 *   1. Implements custom data structures (LinkedList, HashTable with 64-bit
 *      FNV-1a BigInt + separate chaining + full key equality, circular Queue,
 *      LIFO Stack, and stable mergeSort).
 *   2. Bit-for-bit binary compatible with bin/ilcde.exe (.ilcde 48-byte
 *      little-endian "ILCD" header, "IR\x01" LEB128 stream, 32 KB trigram
 *      hash-chain LZ77 with 8-item flag-bitmask framing, and dual IEEE 802.3
 *      CRC32 checksums).
 *   3. Works offline and over file:// (includes pure-JS SHA-256 fallback when
 *      Web Crypto subtle is restricted on non-HTTPS/file origins).
 */

(function () {
  "use strict";

  /* ==================== Constants & Enums ==================== */

  const LE_NONE = 0;
  const LE_LF = 1;
  const LE_CRLF = 2;
  const LE_CR = 3;

  const SENTINEL_BYTE = 0x1f;
  const PARAM_ESC_LITERAL = 0;
  const PARAM_TIME = 1;
  const PARAM_UUID = 2;
  const PARAM_IP = 3;
  const PARAM_HEX = 4;
  const PARAM_ID = 5;

  const LZ77_WINDOW_SIZE = 32768;
  const LZ77_MIN_MATCH = 3;
  const LZ77_MAX_MATCH = 258;
  const LZ77_MAX_CHAIN = 64;

  const ARCHIVE_HEADER_SIZE = 48;
  const ARCHIVE_VERSION = 1;
  const ARCHIVE_FLAG_INTELLIGENT = 0x01;
  const ARCHIVE_FLAG_EMPTY_FILE = 0x02;

  const FNV64_OFFSET = 14695981039346656037n;
  const FNV64_PRIME = 1099511628211n;
  const MASK_64 = 0xffffffffffffffffn;

  /* ==================== Byte <-> Latin-1 Key Helpers ==================== */

  function bytesToBinaryString(u8) {
    const CHUNK = 8192;
    let out = "";
    for (let i = 0; i < u8.length; i += CHUNK) {
      const slice = u8.subarray(i, Math.min(i + CHUNK, u8.length));
      out += String.fromCharCode.apply(null, slice);
    }
    return out;
  }

  function binaryStringToBytes(bstr) {
    const u8 = new Uint8Array(bstr.length);
    for (let i = 0; i < bstr.length; i++) {
      u8[i] = bstr.charCodeAt(i) & 0xff;
    }
    return u8;
  }

  function utf8Encode(str) {
    return new TextEncoder().encode(str);
  }

  function utf8Decode(u8) {
    return new TextDecoder("utf-8", { fatal: false }).decode(u8);
  }

  function lineEndingLabel(ending) {
    if (ending === LE_LF) return "LF";
    if (ending === LE_CRLF) return "CRLF";
    if (ending === LE_CR) return "CR";
    return "NONE";
  }

  function concatUint8Arrays(chunks) {
    let total = 0;
    for (let i = 0; i < chunks.length; i++) total += chunks[i].length;
    const out = new Uint8Array(total);
    let offset = 0;
    for (let i = 0; i < chunks.length; i++) {
      out.set(chunks[i], offset);
      offset += chunks[i].length;
    }
    return out;
  }

  /* ==================== Phase 1: Custom Data Structures ==================== */

  function fnv1a64BinaryString(bstr) {
    let hash = FNV64_OFFSET;
    for (let i = 0; i < bstr.length; i++) {
      hash ^= BigInt(bstr.charCodeAt(i) & 0xff);
      hash = (hash * FNV64_PRIME) & MASK_64;
    }
    return hash;
  }

  function formatHex64(bigVal) {
    return "0x" + bigVal.toString(16).padStart(16, "0");
  }

  function formatHex32(u32) {
    return "0x" + (u32 >>> 0).toString(16).padStart(8, "0");
  }

  /* Custom Singly LinkedList used for HashTable separate chaining */
  class LinkedListNode {
    constructor(value) {
      this.value = value;
      this.next = null;
    }
  }

  class LinkedList {
    constructor() {
      this.head = null;
      this.tail = null;
      this.length = 0;
    }

    pushBack(value) {
      const node = new LinkedListNode(value);
      if (!this.head) {
        this.head = node;
        this.tail = node;
      } else {
        this.tail.next = node;
        this.tail = node;
      }
      this.length++;
    }

    removeWhere(predicate) {
      let prev = null;
      let curr = this.head;
      while (curr) {
        if (predicate(curr.value)) {
          if (prev) {
            prev.next = curr.next;
          } else {
            this.head = curr.next;
          }
          if (curr === this.tail) {
            this.tail = prev;
          }
          this.length--;
          return true;
        }
        prev = curr;
        curr = curr.next;
      }
      return false;
    }
  }

  /* Concrete Non-Template HashTable (binaryString -> int) matching include/ds/hash_table.hpp */
  class HashTable {
    constructor(initialBuckets = 16) {
      let cap = 16;
      while (cap < initialBuckets) cap <<= 1;
      this.buckets = Array.from({ length: cap }, () => new LinkedList());
      this.count = 0;
      this.maxLoadFactor = 0.75;
    }

    size() {
      return this.count;
    }

    bucketCount() {
      return this.buckets.length;
    }

    nonEmptyBucketCount() {
      let used = 0;
      for (let i = 0; i < this.buckets.length; i++) {
        if (this.buckets[i].length > 0) used++;
      }
      return used;
    }

    bucketIndexForHash(hash64) {
      return Number(hash64 & BigInt(this.buckets.length - 1));
    }

    rehash(newCap) {
      const oldBuckets = this.buckets;
      this.buckets = Array.from({ length: newCap }, () => new LinkedList());
      for (let i = 0; i < oldBuckets.length; i++) {
        let node = oldBuckets[i].head;
        while (node) {
          const entry = node.value;
          const idx = Number(entry.hash & BigInt(newCap - 1));
          this.buckets[idx].pushBack(entry);
          node = node.next;
        }
      }
    }

    insertOrAssign(key, value) {
      if ((this.count + 1) > this.buckets.length * this.maxLoadFactor) {
        this.rehash(this.buckets.length * 2);
      }
      const h = fnv1a64BinaryString(key);
      const idx = this.bucketIndexForHash(h);
      let node = this.buckets[idx].head;
      while (node) {
        if (node.value.hash === h && node.value.key === key) {
          node.value.value = value;
          return { inserted: false, bucketIndex: idx, hash: h };
        }
        node = node.next;
      }
      this.buckets[idx].pushBack({ key, value, hash: h });
      this.count++;
      return { inserted: true, bucketIndex: idx, hash: h };
    }

    tryGet(key) {
      const h = fnv1a64BinaryString(key);
      const idx = this.bucketIndexForHash(h);
      let node = this.buckets[idx].head;
      while (node) {
        if (node.value.hash === h && node.value.key === key) {
          return { found: true, value: node.value.value, bucketIndex: idx, hash: h };
        }
        node = node.next;
      }
      return { found: false, value: -1, bucketIndex: idx, hash: h };
    }

    erase(key) {
      const h = fnv1a64BinaryString(key);
      const idx = this.bucketIndexForHash(h);
      const removed = this.buckets[idx].removeWhere(
        (entry) => entry.hash === h && entry.key === key
      );
      if (removed) this.count--;
      return { removed, bucketIndex: idx, hash: h };
    }
  }

  /* Circular Ring-Buffer FIFO Queue matching include/ds/queue.hpp */
  class Queue {
    constructor(initialCap = 16) {
      this.buf = new Array(initialCap);
      this.head = 0;
      this.tail = 0;
      this.count = 0;
    }

    empty() {
      return this.count === 0;
    }

    size() {
      return this.count;
    }

    enqueue(item) {
      if (this.count === this.buf.length) {
        const next = new Array(this.buf.length * 2);
        for (let i = 0; i < this.count; i++) {
          next[i] = this.buf[(this.head + i) % this.buf.length];
        }
        this.buf = next;
        this.head = 0;
        this.tail = this.count;
      }
      this.buf[this.tail] = item;
      this.tail = (this.tail + 1) % this.buf.length;
      this.count++;
    }

    dequeue() {
      if (this.count === 0) throw new Error("Queue underflow");
      const item = this.buf[this.head];
      this.buf[this.head] = undefined;
      this.head = (this.head + 1) % this.buf.length;
      this.count--;
      return item;
    }
  }

  /* Array-Backed LIFO Stack matching include/ds/stack.hpp */
  class Stack {
    constructor() {
      this.items = [];
    }

    push(item) {
      this.items.push(item);
    }

    popValue() {
      if (this.items.length === 0) throw new Error("Stack underflow");
      return this.items.pop();
    }

    size() {
      return this.items.length;
    }

    empty() {
      return this.items.length === 0;
    }

    toArrayTopFirst(limit = 10) {
      const out = [];
      for (let i = this.items.length - 1; i >= 0 && out.length < limit; i--) {
        out.push(this.items[i]);
      }
      return out;
    }
  }

  /* Stable Top-Down MergeSort matching include/ds/merge_sort.hpp */
  function mergeSort(arr, compareFn) {
    if (arr.length <= 1) return arr.slice();
    const aux = new Array(arr.length);
    const copy = arr.slice();

    function sortRange(lo, hi) {
      if (hi - lo <= 1) return;
      const mid = (lo + hi) >>> 1;
      sortRange(lo, mid);
      sortRange(mid, hi);
      let i = lo;
      let j = mid;
      for (let k = lo; k < hi; k++) {
        if (i < mid && (j >= hi || compareFn(copy[i], copy[j]) <= 0)) {
          aux[k] = copy[i++];
        } else {
          aux[k] = copy[j++];
        }
      }
      for (let k = lo; k < hi; k++) copy[k] = aux[k];
    }

    sortRange(0, copy.length);
    return copy;
  }

  /* ==================== Phase 2.1: InputHandler ==================== */

  function parseBytesToEntries(u8) {
    const entries = [];
    const n = u8.length;
    if (n === 0) return entries;

    let lineStart = 0;
    let i = 0;
    while (i < n) {
      const b = u8[i];
      if (b === 0x0d) {
        const lineBytes = u8.subarray(lineStart, i);
        if (i + 1 < n && u8[i + 1] === 0x0a) {
          entries.push({ content: bytesToBinaryString(lineBytes), ending: LE_CRLF });
          i += 2;
        } else {
          entries.push({ content: bytesToBinaryString(lineBytes), ending: LE_CR });
          i += 1;
        }
        lineStart = i;
      } else if (b === 0x0a) {
        const lineBytes = u8.subarray(lineStart, i);
        entries.push({ content: bytesToBinaryString(lineBytes), ending: LE_LF });
        i += 1;
        lineStart = i;
      } else {
        i++;
      }
    }

    if (lineStart < n) {
      entries.push({
        content: bytesToBinaryString(u8.subarray(lineStart, n)),
        ending: LE_NONE
      });
    }
    return entries;
  }

  function entriesToRawBytes(entries) {
    const chunks = [];
    for (let i = 0; i < entries.length; i++) {
      chunks.push(binaryStringToBytes(entries[i].content));
      const e = entries[i].ending;
      if (e === LE_LF) chunks.push(new Uint8Array([0x0a]));
      else if (e === LE_CRLF) chunks.push(new Uint8Array([0x0d, 0x0a]));
      else if (e === LE_CR) chunks.push(new Uint8Array([0x0d]));
    }
    return concatUint8Arrays(chunks);
  }

  /* ==================== Phase 2.2: Deterministic Preprocessor ==================== */

  function isAsciiDigit(code) {
    return code >= 0x30 && code <= 0x39;
  }

  function isAsciiHex(code) {
    return (
      (code >= 0x30 && code <= 0x39) ||
      (code >= 0x61 && code <= 0x66) ||
      (code >= 0x41 && code <= 0x46)
    );
  }

  function isWordChar(code) {
    return (
      (code >= 0x30 && code <= 0x39) ||
      (code >= 0x41 && code <= 0x5a) ||
      (code >= 0x61 && code <= 0x7a) ||
      code === 0x5f
    );
  }

  function isEndBoundary(s, end) {
    return end >= s.length || !isWordChar(s.charCodeAt(end));
  }

  function parseFixedDigits(s, pos, count) {
    if (pos + count > s.length) return -1;
    let val = 0;
    for (let i = 0; i < count; i++) {
      const c = s.charCodeAt(pos + i);
      if (!isAsciiDigit(c)) return -1;
      val = val * 10 + (c - 0x30);
    }
    return val;
  }

  const MONTHS = ["Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"];

  function matchMonthAbbrev(s, pos) {
    if (pos + 3 > s.length) return false;
    const sub = s.slice(pos, pos + 3);
    return MONTHS.indexOf(sub) !== -1;
  }

  function matchHmsTime(s, pos) {
    if (pos + 8 > s.length) return 0;
    if (s.charCodeAt(pos + 2) !== 0x3a || s.charCodeAt(pos + 5) !== 0x3a) return 0;
    const hh = parseFixedDigits(s, pos, 2);
    const mm = parseFixedDigits(s, pos + 3, 2);
    const ss = parseFixedDigits(s, pos + 6, 2);
    if (hh < 0 || mm < 0 || ss < 0 || hh > 23 || mm > 59 || ss > 60) return 0;

    let end = pos + 8;
    if (end < s.length && (s.charCodeAt(end) === 0x2e || s.charCodeAt(end) === 0x2c)) {
      let frac = end + 1;
      let digits = 0;
      while (frac < s.length && isAsciiDigit(s.charCodeAt(frac)) && digits < 9) {
        frac++;
        digits++;
      }
      if (digits > 0) end = frac;
    }
    return end - pos;
  }

  function matchHmTime(s, pos) {
    if (pos + 5 > s.length || s.charCodeAt(pos + 2) !== 0x3a) return 0;
    const hh = parseFixedDigits(s, pos, 2);
    const mm = parseFixedDigits(s, pos + 3, 2);
    if (hh < 0 || mm < 0 || hh > 23 || mm > 59) return 0;
    if (pos + 6 < s.length && s.charCodeAt(pos + 5) === 0x3a && isAsciiDigit(s.charCodeAt(pos + 6))) {
      return 0;
    }
    return 5;
  }

  function matchTimezoneSuffix(s, pos) {
    if (pos >= s.length) return 0;
    const ch = s.charCodeAt(pos);
    if (ch === 0x5a || ch === 0x7a) return 1;
    if (ch === 0x2b || ch === 0x2d) {
      if (pos + 6 <= s.length && s.charCodeAt(pos + 3) === 0x3a) {
        const h = parseFixedDigits(s, pos + 1, 2);
        const m = parseFixedDigits(s, pos + 4, 2);
        if (h >= 0 && m >= 0 && h <= 23 && m <= 59) return 6;
      }
      if (pos + 5 <= s.length) {
        const h = parseFixedDigits(s, pos + 1, 2);
        const m = parseFixedDigits(s, pos + 3, 2);
        if (h >= 0 && m >= 0 && h <= 23 && m <= 59) return 5;
      }
    }
    return 0;
  }

  function matchTimestamp(s, pos) {
    const n = s.length;
    /* 1. ISO-8601 / slash date */
    if (pos + 10 <= n) {
      const sep = s.charCodeAt(pos + 4);
      if ((sep === 0x2d || sep === 0x2f) && s.charCodeAt(pos + 7) === sep) {
        const yr = parseFixedDigits(s, pos, 4);
        const mo = parseFixedDigits(s, pos + 5, 2);
        const dy = parseFixedDigits(s, pos + 8, 2);
        if (yr >= 0 && mo >= 1 && mo <= 12 && dy >= 1 && dy <= 31) {
          let end = pos + 10;
          if (end < n) {
            const tc = s.charCodeAt(end);
            if (tc === 0x54 || tc === 0x74 || tc === 0x20) {
              const tpos = end + 1;
              let tlen = matchHmsTime(s, tpos);
              if (tlen === 0) tlen = matchHmTime(s, tpos);
              if (tlen > 0) {
                end = tpos + tlen;
                end += matchTimezoneSuffix(s, end);
              }
            }
          }
          if (isEndBoundary(s, end)) return end - pos;
        }
      }
    }

    /* 2. Apache CLF date: DD/Mon/YYYY:HH:MM:SS [+-]DDDD */
    if (
      pos + 20 <= n &&
      s.charCodeAt(pos + 2) === 0x2f &&
      s.charCodeAt(pos + 6) === 0x2f &&
      s.charCodeAt(pos + 11) === 0x3a
    ) {
      const dy = parseFixedDigits(s, pos, 2);
      const yr = parseFixedDigits(s, pos + 7, 4);
      if (dy >= 1 && dy <= 31 && matchMonthAbbrev(s, pos + 3) && yr >= 0) {
        const tlen = matchHmsTime(s, pos + 12);
        if (tlen > 0) {
          let end = pos + 12 + tlen;
          if (
            end + 6 <= n &&
            s.charCodeAt(end) === 0x20 &&
            (s.charCodeAt(end + 1) === 0x2b || s.charCodeAt(end + 1) === 0x2d)
          ) {
            const h = parseFixedDigits(s, end + 2, 2);
            const m = parseFixedDigits(s, end + 4, 2);
            if (h >= 0 && m >= 0 && h <= 23 && m <= 59) end += 6;
          }
          if (isEndBoundary(s, end)) return end - pos;
        }
      }
    }

    /* 3. Syslog: Mon DD HH:MM:SS or Mon  D HH:MM:SS */
    if (
      pos + 15 <= n &&
      matchMonthAbbrev(s, pos) &&
      s.charCodeAt(pos + 3) === 0x20 &&
      s.charCodeAt(pos + 6) === 0x20
    ) {
      let validDay = false;
      if (s.charCodeAt(pos + 4) === 0x20 && isAsciiDigit(s.charCodeAt(pos + 5))) {
        const d = s.charCodeAt(pos + 5) - 0x30;
        validDay = d >= 1 && d <= 9;
      } else {
        const d = parseFixedDigits(s, pos + 4, 2);
        validDay = d >= 1 && d <= 31;
      }
      if (validDay) {
        const tlen = matchHmsTime(s, pos + 7);
        if (tlen > 0 && isEndBoundary(s, pos + 7 + tlen)) return 7 + tlen;
      }
    }

    /* 4. Standalone clock time */
    const hmsLen = matchHmsTime(s, pos);
    if (hmsLen > 0 && isEndBoundary(s, pos + hmsLen)) return hmsLen;
    const hmLen = matchHmTime(s, pos);
    if (hmLen > 0 && isEndBoundary(s, pos + hmLen)) return hmLen;

    return 0;
  }

  function matchUuid(s, pos) {
    if (pos + 36 > s.length) return 0;
    for (let i = 0; i < 36; i++) {
      const c = s.charCodeAt(pos + i);
      if (i === 8 || i === 13 || i === 18 || i === 23) {
        if (c !== 0x2d) return 0;
      } else if (!isAsciiHex(c)) {
        return 0;
      }
    }
    return isEndBoundary(s, pos + 36) ? 36 : 0;
  }

  function matchIpv4(s, pos) {
    if (pos >= 2 && s.charCodeAt(pos - 1) === 0x2e && isAsciiDigit(s.charCodeAt(pos - 2))) {
      return 0;
    }
    const n = s.length;
    let cursor = pos;
    for (let part = 0; part < 4; part++) {
      if (part > 0) {
        if (cursor >= n || s.charCodeAt(cursor) !== 0x2e) return 0;
        cursor++;
      }
      let val = 0;
      let digits = 0;
      while (cursor < n && isAsciiDigit(s.charCodeAt(cursor))) {
        val = val * 10 + (s.charCodeAt(cursor) - 0x30);
        cursor++;
        digits++;
        if (digits > 3) return 0;
      }
      if (digits === 0 || val > 255) return 0;
    }
    if (cursor + 1 < n && s.charCodeAt(cursor) === 0x2e && isAsciiDigit(s.charCodeAt(cursor + 1))) {
      return 0;
    }
    return isEndBoundary(s, cursor) ? cursor - pos : 0;
  }

  function matchHex(s, pos) {
    const n = s.length;
    if (pos + 3 > n) return 0;
    if (s.charCodeAt(pos) !== 0x30) return 0;
    const x = s.charCodeAt(pos + 1);
    if (x !== 0x78 && x !== 0x58) return 0;
    let cursor = pos + 2;
    let digits = 0;
    while (cursor < n && isAsciiHex(s.charCodeAt(cursor))) {
      cursor++;
      digits++;
    }
    if (digits === 0 || !isEndBoundary(s, cursor)) return 0;
    return cursor - pos;
  }

  function canStartNegativeNumber(s, pos) {
    if (pos === 0) return true;
    const prev = s.charCodeAt(pos - 1);
    return (
      prev === 0x20 ||
      prev === 0x09 ||
      prev === 0x0a ||
      prev === 0x0d ||
      prev === 0x0b ||
      prev === 0x0c ||
      prev === 0x3d || // '='
      prev === 0x3a || // ':'
      prev === 0x5b || // '['
      prev === 0x28 || // '('
      prev === 0x2c    // ','
    );
  }

  function matchNumber(s, pos) {
    if (pos >= 2 && s.charCodeAt(pos - 1) === 0x2e && isAsciiDigit(s.charCodeAt(pos - 2))) {
      return 0;
    }
    const n = s.length;
    let cursor = pos;
    if (s.charCodeAt(cursor) === 0x2d) {
      if (!canStartNegativeNumber(s, pos) || cursor + 1 >= n || !isAsciiDigit(s.charCodeAt(cursor + 1))) {
        return 0;
      }
      cursor++;
    } else if (!isAsciiDigit(s.charCodeAt(cursor))) {
      return 0;
    }

    while (cursor < n && isAsciiDigit(s.charCodeAt(cursor))) cursor++;

    if (cursor + 1 < n && s.charCodeAt(cursor) === 0x2e && isAsciiDigit(s.charCodeAt(cursor + 1))) {
      let frac = cursor + 1;
      while (frac < n && isAsciiDigit(s.charCodeAt(frac))) frac++;
      cursor = frac;
    }

    if (cursor + 1 < n && s.charCodeAt(cursor) === 0x2e && isAsciiDigit(s.charCodeAt(cursor + 1))) {
      return 0;
    }
    return isEndBoundary(s, cursor) ? cursor - pos : 0;
  }

  function normalizeEntry(rawEntry) {
    const s = rawEntry.content;
    const n = s.length;
    const params = [];
    let tpl = "";
    let pos = 0;

    while (pos < n) {
      const code = s.charCodeAt(pos);
      if (code === SENTINEL_BYTE) {
        tpl += String.fromCharCode(SENTINEL_BYTE, PARAM_ESC_LITERAL);
        pos++;
        continue;
      }

      const atStart = pos === 0 || !isWordChar(s.charCodeAt(pos - 1));
      if (atStart) {
        let len = 0;
        let ptype = PARAM_ID;

        len = matchTimestamp(s, pos);
        if (len > 0) {
          ptype = PARAM_TIME;
        } else if ((len = matchUuid(s, pos)) > 0) {
          ptype = PARAM_UUID;
        } else if ((len = matchIpv4(s, pos)) > 0) {
          ptype = PARAM_IP;
        } else if ((len = matchHex(s, pos)) > 0) {
          ptype = PARAM_HEX;
        } else if ((len = matchNumber(s, pos)) > 0) {
          ptype = PARAM_ID;
        }

        if (len > 0) {
          tpl += String.fromCharCode(SENTINEL_BYTE, ptype);
          params.push(s.slice(pos, pos + len));
          pos += len;
          continue;
        }
      }

      tpl += s[pos];
      pos++;
    }

    return {
      normalizedTemplate: tpl,
      params,
      ending: rawEntry.ending
    };
  }

  function paramPlaceholderText(tag) {
    if (tag === PARAM_TIME) return "{TIME}";
    if (tag === PARAM_UUID) return "{UUID}";
    if (tag === PARAM_IP) return "{IP}";
    if (tag === PARAM_HEX) return "{HEX}";
    if (tag === PARAM_ID) return "{ID}";
    return "";
  }

  function formatTemplateForDisplay(normalizedTemplate) {
    const bytes = [];
    for (let i = 0; i < normalizedTemplate.length; i++) {
      const b = normalizedTemplate.charCodeAt(i);
      if (b === SENTINEL_BYTE && i + 1 < normalizedTemplate.length) {
        const tag = normalizedTemplate.charCodeAt(++i);
        if (tag === PARAM_ESC_LITERAL) {
          bytes.push(SENTINEL_BYTE);
        } else {
          const ph = paramPlaceholderText(tag);
          for (let k = 0; k < ph.length; k++) bytes.push(ph.charCodeAt(k));
        }
      } else {
        bytes.push(b);
      }
    }
    return utf8Decode(new Uint8Array(bytes));
  }

  function reconstructLine(normalizedTemplate, paramPool, cursorObj) {
    let out = "";
    const n = normalizedTemplate.length;
    for (let i = 0; i < n; i++) {
      const b = normalizedTemplate.charCodeAt(i);
      if (b === SENTINEL_BYTE) {
        if (i + 1 >= n) throw new Error("Corrupted template: dangling sentinel byte.");
        const tag = normalizedTemplate.charCodeAt(++i);
        if (tag === PARAM_ESC_LITERAL) {
          out += String.fromCharCode(SENTINEL_BYTE);
        } else if (tag >= PARAM_TIME && tag <= PARAM_ID) {
          if (cursorObj.index >= paramPool.length) {
            throw new Error("Corrupted IR stream: parameter pool exhausted early.");
          }
          out += paramPool[cursorObj.index++];
        } else {
          throw new Error("Corrupted template: invalid placeholder type tag.");
        }
      } else {
        out += normalizedTemplate[i];
      }
    }
    return out;
  }

  /* ==================== Phase 2.3: PatternDeduplicator & IRSerializer ==================== */

  function deduplicateEntries(rawEntries) {
    const stream = {
      templates: [],
      templateCounts: [],
      records: [],
      paramPool: [],
      recordParamsView: [],
      totalEntries: rawEntries.length,
      exactDupCount: 0,
      templateRepeatCount: 0
    };
    if (rawEntries.length === 0) return stream;

    const exactTable = new HashTable();
    const tplTable = new HashTable();
    const entryTemplateIds = [];

    for (let i = 0; i < rawEntries.length; i++) {
      const raw = rawEntries[i];
      const exactHit = exactTable.tryGet(raw.content);
      if (exactHit.found) {
        const firstIdx = exactHit.value;
        stream.records.push({ isExactDup: true, refId: firstIdx, ending: raw.ending });
        stream.recordParamsView.push([]);
        stream.exactDupCount++;
        const underTpl = entryTemplateIds[firstIdx];
        stream.templateCounts[underTpl]++;
        entryTemplateIds.push(underTpl);
        continue;
      }

      exactTable.insertOrAssign(raw.content, i);
      const norm = normalizeEntry(raw);
      const tplHit = tplTable.tryGet(norm.normalizedTemplate);
      let tplId;
      if (tplHit.found) {
        tplId = tplHit.value;
        stream.templateRepeatCount++;
        stream.templateCounts[tplId]++;
      } else {
        tplId = stream.templates.length;
        tplTable.insertOrAssign(norm.normalizedTemplate, tplId);
        stream.templates.push(norm.normalizedTemplate);
        stream.templateCounts.push(1);
      }

      entryTemplateIds.push(tplId);
      stream.records.push({ isExactDup: false, refId: tplId, ending: raw.ending });
      stream.recordParamsView.push(norm.params);
      for (let p = 0; p < norm.params.length; p++) {
        stream.paramPool.push(norm.params[p]);
      }
    }

    return stream;
  }

  function getRankedTemplates(stream) {
    const items = [];
    for (let i = 0; i < stream.templates.length; i++) {
      items.push({
        templateId: i,
        count: stream.templateCounts[i],
        rawTemplate: stream.templates[i],
        displayTemplate: formatTemplateForDisplay(stream.templates[i])
      });
    }
    return mergeSort(items, (a, b) => {
      if (a.count !== b.count) return b.count - a.count;
      return a.templateId - b.templateId;
    });
  }

  function writeVarint(valNumber, outArr) {
    let v = BigInt(valNumber);
    do {
      let byte = Number(v & 0x7fn);
      v >>= 7n;
      if (v !== 0n) byte |= 0x80;
      outArr.push(byte);
    } while (v !== 0n);
  }

  function readVarint(u8, cursorObj) {
    let val = 0n;
    let shift = 0n;
    for (let step = 0; step < 10; step++) {
      if (cursorObj.index >= u8.length) {
        throw new Error("Corrupted IR stream: unexpected EOF while reading varint.");
      }
      const byte = u8[cursorObj.index++];
      if (step === 9 && (byte & 0xfe) !== 0) {
        throw new Error("Corrupted IR stream: varint overflows 64-bit integer.");
      }
      val |= BigInt(byte & 0x7f) << shift;
      if ((byte & 0x80) === 0) return Number(val);
      shift += 7n;
    }
    throw new Error("Corrupted IR stream: malformed varint sequence.");
  }

  function writeLengthPrefixed(bstr, outArr) {
    writeVarint(bstr.length, outArr);
    for (let i = 0; i < bstr.length; i++) {
      outArr.push(bstr.charCodeAt(i) & 0xff);
    }
  }

  function readLengthPrefixed(u8, cursorObj) {
    const len = readVarint(u8, cursorObj);
    if (len > u8.length - cursorObj.index) {
      throw new Error("Corrupted IR stream: length-prefixed string exceeds buffer.");
    }
    const slice = u8.subarray(cursorObj.index, cursorObj.index + len);
    cursorObj.index += len;
    return bytesToBinaryString(slice);
  }

  function serializeIR(stream) {
    const out = [0x49, 0x52, 0x01]; // "IR\x01"
    writeVarint(stream.templates.length, out);
    writeVarint(stream.records.length, out);
    writeVarint(stream.paramPool.length, out);

    for (let t = 0; t < stream.templates.length; t++) {
      writeLengthPrefixed(stream.templates[t], out);
    }

    for (let i = 0; i < stream.records.length; i++) {
      const rec = stream.records[i];
      let ctrl = 0;
      if (rec.isExactDup) ctrl |= 0x80;
      ctrl |= (rec.ending & 0x03) << 5;
      const hasCont = rec.refId >= 16;
      if (hasCont) ctrl |= 0x10;
      ctrl |= rec.refId & 0x0f;
      out.push(ctrl);
      if (hasCont) {
        writeVarint(Math.floor(rec.refId / 16), out);
      }
    }

    for (let p = 0; p < stream.paramPool.length; p++) {
      writeLengthPrefixed(stream.paramPool[p], out);
    }

    return new Uint8Array(out);
  }

  function deserializeIRAndExpand(irBytes) {
    if (irBytes.length < 3 || irBytes[0] !== 0x49 || irBytes[1] !== 0x52 || irBytes[2] !== 0x01) {
      throw new Error("Corrupted IR stream: invalid or missing 'IR\\x01' magic header.");
    }
    const cursor = { index: 3 };
    const numTemplates = readVarint(irBytes, cursor);
    const numRecords = readVarint(irBytes, cursor);
    const numParams = readVarint(irBytes, cursor);

    if (numTemplates > irBytes.length || numRecords > irBytes.length || numParams > irBytes.length) {
      throw new Error("Corrupted IR stream: section counts exceed payload bounds.");
    }

    const templates = [];
    const tplSlots = [];
    for (let t = 0; t < numTemplates; t++) {
      const tpl = readLengthPrefixed(irBytes, cursor);
      let slots = 0;
      for (let i = 0; i < tpl.length; i++) {
        if (tpl.charCodeAt(i) === SENTINEL_BYTE) {
          if (i + 1 >= tpl.length) throw new Error("Corrupted IR template: dangling sentinel.");
          const tag = tpl.charCodeAt(++i);
          if (tag === PARAM_ESC_LITERAL) {
            /* literal 0x1F */
          } else if (tag >= PARAM_TIME && tag <= PARAM_ID) {
            slots++;
          } else {
            throw new Error("Corrupted IR template: invalid placeholder tag.");
          }
        }
      }
      templates.push(tpl);
      tplSlots.push(slots);
    }

    const records = [];
    let expectedParams = 0;
    for (let i = 0; i < numRecords; i++) {
      if (cursor.index >= irBytes.length) {
        throw new Error("Corrupted IR stream: truncated entry descriptors.");
      }
      const ctrl = irBytes[cursor.index++];
      const isExactDup = (ctrl & 0x80) !== 0;
      const ending = (ctrl >>> 5) & 0x03;
      const hasCont = (ctrl & 0x10) !== 0;
      let refId = ctrl & 0x0f;
      if (hasCont) {
        const high = readVarint(irBytes, cursor);
        refId = refId + high * 16;
      }
      if (isExactDup) {
        if (refId < 0 || refId >= i) {
          throw new Error("Corrupted IR stream: exact-dup index out of bounds.");
        }
      } else {
        if (refId < 0 || refId >= templates.length) {
          throw new Error("Corrupted IR stream: template reference out of bounds.");
        }
        expectedParams += tplSlots[refId];
      }
      records.push({ isExactDup, refId, ending });
    }

    if (expectedParams !== numParams) {
      throw new Error("Corrupted IR stream: parameter count mismatch.");
    }

    const paramPool = [];
    for (let p = 0; p < numParams; p++) {
      paramPool.push(readLengthPrefixed(irBytes, cursor));
    }

    if (cursor.index !== irBytes.length) {
      throw new Error("Corrupted IR stream: unexpected trailing bytes.");
    }

    const entries = [];
    const paramCursor = { index: 0 };
    for (let i = 0; i < records.length; i++) {
      const rec = records[i];
      if (rec.isExactDup) {
        entries.push({ content: entries[rec.refId].content, ending: rec.ending });
      } else {
        const content = reconstructLine(templates[rec.refId], paramPool, paramCursor);
        entries.push({ content, ending: rec.ending });
      }
    }
    return entries;
  }

  /* ==================== Phase 3.1: Hash-Chain LZ77 Engine ==================== */

  function hashTrigram(u8, pos) {
    return ((u8[pos] << 10) ^ (u8[pos + 1] << 5) ^ u8[pos + 2]) & (LZ77_WINDOW_SIZE - 1);
  }

  function insertTrigram(u8, pos, head, prev) {
    const h = hashTrigram(u8, pos);
    const slot = pos & (LZ77_WINDOW_SIZE - 1);
    prev[slot] = head[h];
    head[h] = pos;
  }

  function lz77Compress(u8) {
    const n = u8.length;
    if (n === 0) {
      return { compressed: new Uint8Array(0), literalCount: 0, matchCount: 0 };
    }

    const head = new Int32Array(LZ77_WINDOW_SIZE);
    const prev = new Int32Array(LZ77_WINDOW_SIZE);
    head.fill(-1);
    prev.fill(-1);

    const out = [];
    let literalCount = 0;
    let matchCount = 0;
    let pos = 0;
    let flagPos = 0;
    let flagByte = 0;
    let bitIdx = 0;

    while (pos < n) {
      if (bitIdx === 0) {
        flagPos = out.length;
        flagByte = 0;
        out.push(0);
      }

      let bestOffset = 0;
      let bestLen = 0;

      if (pos + LZ77_MIN_MATCH <= n) {
        const maxLen = Math.min(LZ77_MAX_MATCH, n - pos);
        const h = hashTrigram(u8, pos);
        let cand = head[h];
        let steps = 0;

        while (cand >= 0 && steps < LZ77_MAX_CHAIN) {
          if (cand >= pos) break;
          const dist = pos - cand;
          if (dist > LZ77_WINDOW_SIZE) break;

          if (
            bestLen === 0 ||
            (bestLen < maxLen && u8[cand + bestLen] === u8[pos + bestLen])
          ) {
            let len = 0;
            while (len < maxLen && u8[cand + len] === u8[pos + len]) len++;
            if (len >= LZ77_MIN_MATCH && len > bestLen) {
              bestLen = len;
              bestOffset = dist;
              if (bestLen === maxLen) break;
            }
          }
          cand = prev[cand & (LZ77_WINDOW_SIZE - 1)];
          steps++;
        }
      }

      if (bestLen >= LZ77_MIN_MATCH) {
        flagByte |= 1 << bitIdx;
        const codedOffset = bestOffset - 1;
        const codedLen = bestLen - LZ77_MIN_MATCH;
        out.push(codedOffset & 0xff, (codedOffset >>> 8) & 0xff, codedLen & 0xff);
        matchCount++;

        for (let k = 0; k < bestLen; k++) {
          const insPos = pos + k;
          if (insPos + LZ77_MIN_MATCH <= n) {
            insertTrigram(u8, insPos, head, prev);
          }
        }
        pos += bestLen;
      } else {
        out.push(u8[pos]);
        literalCount++;
        if (pos + LZ77_MIN_MATCH <= n) {
          insertTrigram(u8, pos, head, prev);
        }
        pos += 1;
      }

      bitIdx++;
      if (bitIdx === 8) {
        out[flagPos] = flagByte;
        bitIdx = 0;
      }
    }

    if (bitIdx > 0) {
      out[flagPos] = flagByte;
    }

    return {
      compressed: new Uint8Array(out),
      literalCount,
      matchCount
    };
  }

  function lz77Decompress(compBytes, expectedSize) {
    if (expectedSize === 0) {
      if (compBytes.length !== 0) {
        throw new Error("Corrupted LZ77 stream: expected empty payload.");
      }
      return new Uint8Array(0);
    }

    const out = new Uint8Array(expectedSize);
    let outPos = 0;
    let inPos = 0;
    const inLen = compBytes.length;

    while (inPos < inLen) {
      const flag = compBytes[inPos++];
      for (let bit = 0; bit < 8; bit++) {
        if (outPos === expectedSize) {
          if ((flag >>> bit) !== 0 || inPos !== inLen) {
            throw new Error("Corrupted LZ77 stream: non-zero padding bits or trailing data.");
          }
          break;
        }

        const isMatch = ((flag >>> bit) & 1) !== 0;
        if (isMatch) {
          if (inPos + 3 > inLen) {
            throw new Error("Corrupted LZ77 stream: truncated 3-byte match token.");
          }
          const offset = (compBytes[inPos] | (compBytes[inPos + 1] << 8)) + 1;
          const length = compBytes[inPos + 2] + LZ77_MIN_MATCH;
          inPos += 3;

          if (offset > outPos) {
            throw new Error("Corrupted LZ77 stream: match offset precedes start of buffer.");
          }
          if (outPos + length > expectedSize) {
            throw new Error("Corrupted LZ77 stream: match overflows uncompressed size.");
          }
          let src = outPos - offset;
          for (let k = 0; k < length; k++) {
            out[outPos++] = out[src++];
          }
        } else {
          if (inPos >= inLen) {
            throw new Error("Corrupted LZ77 stream: truncated literal token.");
          }
          out[outPos++] = compBytes[inPos++];
        }
      }
    }

    if (outPos !== expectedSize) {
      throw new Error("Corrupted LZ77 stream: output length mismatch.");
    }
    return out;
  }

  /* ==================== Phase 3.2: IEEE 802.3 CRC32 & 48-B Binary Container ==================== */

  const CRC32_TABLE = (function () {
    const tbl = new Uint32Array(256);
    for (let i = 0; i < 256; i++) {
      let c = i;
      for (let k = 0; k < 8; k++) {
        c = (c & 1) ? (0xedb88320 ^ (c >>> 1)) : (c >>> 1);
      }
      tbl[i] = c >>> 0;
    }
    return tbl;
  })();

  function computeCrc32(u8) {
    let crc = 0xffffffff;
    for (let i = 0; i < u8.length; i++) {
      crc = CRC32_TABLE[(crc ^ u8[i]) & 0xff] ^ (crc >>> 8);
    }
    return (crc ^ 0xffffffff) >>> 0;
  }

  /* Pure-JS SHA-256 (works identically on file:// and https://) */
  const SHA256_K = new Uint32Array([
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2
  ]);

  function rotr32(x, n) {
    return (x >>> n) | (x << (32 - n));
  }

  function sha256HexSync(u8) {
    const bitLenHi = Math.floor((u8.length * 8) / 0x100000000);
    const bitLenLo = (u8.length * 8) >>> 0;
    const padLen = ((56 - ((u8.length + 1) % 64)) + 64) % 64;
    const total = u8.length + 1 + padLen + 8;
    const buf = new Uint8Array(total);
    buf.set(u8, 0);
    buf[u8.length] = 0x80;
    const dv = new DataView(buf.buffer);
    dv.setUint32(total - 8, bitLenHi, false);
    dv.setUint32(total - 4, bitLenLo, false);

    let h0 = 0x6a09e667, h1 = 0xbb67ae85, h2 = 0x3c6ef372, h3 = 0xa54ff53a;
    let h4 = 0x510e527f, h5 = 0x9b05688c, h6 = 0x1f83d9ab, h7 = 0x5be0cd19;
    const w = new Uint32Array(64);

    for (let off = 0; off < total; off += 64) {
      for (let i = 0; i < 16; i++) w[i] = dv.getUint32(off + i * 4, false);
      for (let i = 16; i < 64; i++) {
        const s0 = rotr32(w[i - 15], 7) ^ rotr32(w[i - 15], 18) ^ (w[i - 15] >>> 3);
        const s1 = rotr32(w[i - 2], 17) ^ rotr32(w[i - 2], 19) ^ (w[i - 2] >>> 10);
        w[i] = (w[i - 16] + s0 + w[i - 7] + s1) >>> 0;
      }

      let a = h0, b = h1, c = h2, d = h3, e = h4, f = h5, g = h6, h = h7;
      for (let i = 0; i < 64; i++) {
        const S1 = rotr32(e, 6) ^ rotr32(e, 11) ^ rotr32(e, 25);
        const ch = (e & f) ^ (~e & g);
        const temp1 = (h + S1 + ch + SHA256_K[i] + w[i]) >>> 0;
        const S0 = rotr32(a, 2) ^ rotr32(a, 13) ^ rotr32(a, 22);
        const maj = (a & b) ^ (a & c) ^ (b & c);
        const temp2 = (S0 + maj) >>> 0;

        h = g; g = f; f = e;
        e = (d + temp1) >>> 0;
        d = c; c = b; b = a;
        a = (temp1 + temp2) >>> 0;
      }

      h0 = (h0 + a) >>> 0; h1 = (h1 + b) >>> 0; h2 = (h2 + c) >>> 0; h3 = (h3 + d) >>> 0;
      h4 = (h4 + e) >>> 0; h5 = (h5 + f) >>> 0; h6 = (h6 + g) >>> 0; h7 = (h7 + h) >>> 0;
    }

    return [h0, h1, h2, h3, h4, h5, h6, h7]
      .map((v) => v.toString(16).padStart(8, "0").toUpperCase())
      .join("");
  }

  function writeU64LE(dv, offset, num) {
    const big = BigInt(num);
    dv.setUint32(offset, Number(big & 0xffffffffn), true);
    dv.setUint32(offset + 4, Number((big >> 32n) & 0xffffffffn), true);
  }

  function readU64LE(dv, offset) {
    const lo = BigInt(dv.getUint32(offset, true));
    const hi = BigInt(dv.getUint32(offset + 4, true));
    return Number((hi << 32n) | lo);
  }

  function packArchive(intelligentMode, originalSize, entryCount, irSize, originalCrc32, payloadU8) {
    const isEmpty = originalSize === 0;
    let flags = 0;
    if (intelligentMode) flags |= ARCHIVE_FLAG_INTELLIGENT;
    if (isEmpty) flags |= ARCHIVE_FLAG_EMPTY_FILE;

    const payloadCrc32 = isEmpty ? 0 : computeCrc32(payloadU8);
    const archive = new Uint8Array(ARCHIVE_HEADER_SIZE + (isEmpty ? 0 : payloadU8.length));
    const dv = new DataView(archive.buffer);

    archive[0] = 0x49; // 'I'
    archive[1] = 0x4c; // 'L'
    archive[2] = 0x43; // 'C'
    archive[3] = 0x44; // 'D'
    archive[4] = ARCHIVE_VERSION;
    archive[5] = flags;
    dv.setUint16(6, 0, true);

    writeU64LE(dv, 8, isEmpty ? 0 : originalSize);
    writeU64LE(dv, 16, isEmpty ? 0 : entryCount);
    writeU64LE(dv, 24, isEmpty ? 0 : irSize);
    writeU64LE(dv, 32, isEmpty ? 0 : payloadU8.length);
    dv.setUint32(40, isEmpty ? 0 : originalCrc32, true);
    dv.setUint32(44, isEmpty ? 0 : payloadCrc32, true);

    if (!isEmpty) {
      archive.set(payloadU8, ARCHIVE_HEADER_SIZE);
    }

    return {
      archiveBytes: archive,
      header: parseArchiveHeader(archive)
    };
  }

  function parseArchiveHeader(archiveU8) {
    if (archiveU8.length < ARCHIVE_HEADER_SIZE) {
      throw new Error("Gate 1 Failed: Archive smaller than 48-byte 'ILCD' header.");
    }
    if (
      archiveU8[0] !== 0x49 ||
      archiveU8[1] !== 0x4c ||
      archiveU8[2] !== 0x43 ||
      archiveU8[3] !== 0x44
    ) {
      throw new Error("Gate 1 Failed: Invalid magic bytes (expected 'ILCD').");
    }

    const dv = new DataView(archiveU8.buffer, archiveU8.byteOffset, archiveU8.byteLength);
    const version = archiveU8[4];
    const flags = archiveU8[5];
    const reserved = dv.getUint16(6, true);
    const originalSize = readU64LE(dv, 8);
    const entryCount = readU64LE(dv, 16);
    const irSize = readU64LE(dv, 24);
    const compressedSize = readU64LE(dv, 32);
    const originalCrc32 = dv.getUint32(40, true);
    const payloadCrc32 = dv.getUint32(44, true);

    if (version !== ARCHIVE_VERSION) {
      throw new Error("Gate 1 Failed: Unsupported .ilcde format version " + version + ".");
    }
    if (reserved !== 0) {
      throw new Error("Gate 1 Failed: Non-zero reserved header bytes.");
    }
    const allowedMask = ARCHIVE_FLAG_INTELLIGENT | ARCHIVE_FLAG_EMPTY_FILE;
    if ((flags & ~allowedMask) !== 0) {
      throw new Error("Gate 1 Failed: Unknown flag bits set in header.");
    }

    const isIntelligent = (flags & ARCHIVE_FLAG_INTELLIGENT) !== 0;
    const isEmpty = (flags & ARCHIVE_FLAG_EMPTY_FILE) !== 0;

    if (isEmpty) {
      if (
        originalSize !== 0 ||
        entryCount !== 0 ||
        irSize !== 0 ||
        compressedSize !== 0 ||
        originalCrc32 !== 0 ||
        payloadCrc32 !== 0
      ) {
        throw new Error("Gate 1 Failed: Empty-file flag contradicts non-zero metadata.");
      }
    } else if (
      originalSize === 0 ||
      entryCount === 0 ||
      entryCount > originalSize ||
      irSize === 0 ||
      compressedSize === 0
    ) {
      throw new Error("Gate 1 Failed: Header size/count invariants violated.");
    }

    return {
      version,
      flags,
      reserved,
      isIntelligent,
      isEmpty,
      originalSize,
      entryCount,
      irSize,
      compressedSize,
      originalCrc32,
      payloadCrc32
    };
  }

  /* ==================== Phase 3.3: CompressionEngine Orchestrator ==================== */

  function nowMs() {
    return typeof performance !== "undefined" ? performance.now() : Date.now();
  }

  function compressRawBytesIntelligent(rawU8) {
    const t0 = nowMs();
    const originalSize = rawU8.length;
    const originalCrc32 = originalSize === 0 ? 0 : computeCrc32(rawU8);

    if (originalSize === 0) {
      const packed = packArchive(true, 0, 0, 0, 0, new Uint8Array(0));
      return {
        mode: "Intelligent",
        archiveBytes: packed.archiveBytes,
        header: packed.header,
        stream: deduplicateEntries([]),
        rankedTemplates: [],
        lzStats: { literalCount: 0, matchCount: 0 },
        originalSize: 0,
        irSize: 0,
        compressedPayloadSize: 0,
        archiveTotalSize: ARCHIVE_HEADER_SIZE,
        compressionRatio: 0,
        spaceSavedPct: 0,
        dedupRatePct: 0,
        elapsedMs: nowMs() - t0
      };
    }

    const entries = parseBytesToEntries(rawU8);
    /* Feed through FIFO Queue matching SRS FR-02 */
    const fifoQueue = new Queue(Math.max(16, entries.length));
    for (let i = 0; i < entries.length; i++) fifoQueue.enqueue(entries[i]);
    const queuedEntries = [];
    while (!fifoQueue.empty()) queuedEntries.push(fifoQueue.dequeue());

    const stream = deduplicateEntries(queuedEntries);
    const irBytes = serializeIR(stream);
    const lz = lz77Compress(irBytes);
    const packed = packArchive(
      true,
      originalSize,
      stream.totalEntries,
      irBytes.length,
      originalCrc32,
      lz.compressed
    );

    const archiveTotalSize = packed.archiveBytes.length;
    const cr = originalSize / archiveTotalSize;
    const ss = (100 * (originalSize - archiveTotalSize)) / originalSize;
    const uniqueTemplates = stream.templates.length;
    const dr = (100 * (stream.totalEntries - uniqueTemplates)) / stream.totalEntries;

    return {
      mode: "Intelligent",
      archiveBytes: packed.archiveBytes,
      header: packed.header,
      stream,
      rankedTemplates: getRankedTemplates(stream),
      lzStats: { literalCount: lz.literalCount, matchCount: lz.matchCount },
      originalSize,
      irSize: irBytes.length,
      compressedPayloadSize: lz.compressed.length,
      archiveTotalSize,
      compressionRatio: cr,
      spaceSavedPct: ss,
      dedupRatePct: dr,
      elapsedMs: nowMs() - t0
    };
  }

  function compressRawBytesBaseline(rawU8) {
    const t0 = nowMs();
    const originalSize = rawU8.length;
    const originalCrc32 = originalSize === 0 ? 0 : computeCrc32(rawU8);

    if (originalSize === 0) {
      const packed = packArchive(false, 0, 0, 0, 0, new Uint8Array(0));
      return {
        mode: "Baseline",
        archiveBytes: packed.archiveBytes,
        header: packed.header,
        originalSize: 0,
        compressedPayloadSize: 0,
        archiveTotalSize: ARCHIVE_HEADER_SIZE,
        compressionRatio: 0,
        spaceSavedPct: 0,
        elapsedMs: nowMs() - t0
      };
    }

    const entries = parseBytesToEntries(rawU8);
    const lz = lz77Compress(rawU8);
    const packed = packArchive(
      false,
      originalSize,
      entries.length,
      originalSize,
      originalCrc32,
      lz.compressed
    );

    const archiveTotalSize = packed.archiveBytes.length;
    return {
      mode: "Baseline",
      archiveBytes: packed.archiveBytes,
      header: packed.header,
      originalSize,
      compressedPayloadSize: lz.compressed.length,
      archiveTotalSize,
      compressionRatio: originalSize / archiveTotalSize,
      spaceSavedPct: (100 * (originalSize - archiveTotalSize)) / originalSize,
      elapsedMs: nowMs() - t0
    };
  }

  function decompressArchiveBytes(archiveU8) {
    const t0 = nowMs();
    /* Gate 1: Header invariants + exact payload size + payload CRC32 */
    const header = parseArchiveHeader(archiveU8);
    if (archiveU8.length !== ARCHIVE_HEADER_SIZE + header.compressedSize) {
      throw new Error(
        "Gate 1 Failed: Truncated or trailing bytes in .ilcde archive (expected " +
          (ARCHIVE_HEADER_SIZE + header.compressedSize) +
          " B, got " +
          archiveU8.length +
          " B)."
      );
    }

    if (header.isEmpty) {
      return {
        header,
        restoredBytes: new Uint8Array(0),
        gate1Passed: true,
        gate2Passed: true,
        elapsedMs: nowMs() - t0
      };
    }

    const payload = archiveU8.subarray(ARCHIVE_HEADER_SIZE);
    const actualPayloadCrc = computeCrc32(payload);
    if (actualPayloadCrc !== header.payloadCrc32) {
      const err = new Error(
        "Gate 1 Failed: Corrupted .ilcde archive — payload CRC32 mismatch (expected " +
          formatHex32(header.payloadCrc32) +
          ", computed " +
          formatHex32(actualPayloadCrc) +
          ")."
      );
      err.gate = 1;
      throw err;
    }

    /* Unpack LZ77 (and IR if Intelligent mode) */
    let restoredBytes;
    let restoredEntryCount;
    try {
      const unpacked = lz77Decompress(payload, header.irSize);
      if (header.isIntelligent) {
        const entries = deserializeIRAndExpand(unpacked);
        restoredEntryCount = entries.length;
        restoredBytes = entriesToRawBytes(entries);
      } else {
        restoredBytes = unpacked;
        restoredEntryCount = parseBytesToEntries(restoredBytes).length;
      }
    } catch (unpackErr) {
      unpackErr.gate = 2;
      throw unpackErr;
    }

    /* Gate 2: Verify original_size, entry_count, and original_crc32 before returning output */
    if (restoredBytes.length !== header.originalSize) {
      const err = new Error(
        "Gate 2 Failed: Restored byte length (" +
          restoredBytes.length +
          ") does not match header original_size (" +
          header.originalSize +
          ")."
      );
      err.gate = 2;
      throw err;
    }
    if (restoredEntryCount !== header.entryCount) {
      const err = new Error(
        "Gate 2 Failed: Restored entry count (" +
          restoredEntryCount +
          ") does not match header entry_count (" +
          header.entryCount +
          ")."
      );
      err.gate = 2;
      throw err;
    }
    const actualOrigCrc = computeCrc32(restoredBytes);
    if (actualOrigCrc !== header.originalCrc32) {
      const err = new Error(
        "Gate 2 Failed: Original CRC32 mismatch (expected " +
          formatHex32(header.originalCrc32) +
          ", computed " +
          formatHex32(actualOrigCrc) +
          ")."
      );
      err.gate = 2;
      throw err;
    }

    return {
      header,
      restoredBytes,
      gate1Passed: true,
      gate2Passed: true,
      elapsedMs: nowMs() - t0
    };
  }

  /* ==================== Deterministic Synthetic Log Generator ==================== */

  const SRS_EXAMPLE_TEXT =
    "[10:01:00] ERROR Connection timeout at server 192.168.1.10\n" +
    "[10:02:00] ERROR Connection timeout at server 192.168.1.11\n" +
    "[10:03:00] ERROR Connection timeout at server 192.168.1.12\n" +
    "[10:04:00] ERROR Connection timeout at server 192.168.1.10\n";

  function makePrng(seed = 42) {
    let s = seed >>> 0;
    return function nextInt(maxExclusive) {
      s = (Math.imul(1664525, s) + 1013904223) >>> 0;
      return s % maxExclusive;
    };
  }

  function pad2(n) {
    return n < 10 ? "0" + n : "" + n;
  }

  function randomHex(rand, count) {
    const chars = "0123456789abcdef";
    let out = "";
    for (let i = 0; i < count; i++) out += chars[rand(16)];
    return out;
  }

  function randomAlphaWord(rand, len) {
    const chars = "abcdefghijklmnopqrstuvwxyz";
    let out = "";
    for (let i = 0; i < len; i++) out += chars[rand(26)];
    return out;
  }

  function generateSyntheticLogs(profile, lineCount) {
    const rand = makePrng(42 + lineCount);
    const lines = [];

    const exactPool = [
      "[10:00:00] INFO Healthcheck OK on cluster primary node",
      "[10:00:05] WARN Disk cache watermark above threshold on volume data_main",
      "[10:00:10] ERROR Connection timeout at server 192.168.1.10",
      "[10:00:15] INFO Heartbeat acknowledged by replica controller east",
      "[10:00:20] WARN Retry scheduled for upstream payment gateway",
      "[10:00:25] INFO TLS session ticket rotated cleanly on ingress proxy"
    ];

    for (let i = 0; i < lineCount; i++) {
      const hh = pad2(10 + (Math.floor(i / 3600) % 12));
      const mm = pad2(Math.floor(i / 60) % 60);
      const ss = pad2(i % 60);
      const ip = "192.168." + (1 + (i % 4)) + "." + (10 + (i % 45));
      const uuid =
        randomHex(rand, 8) +
        "-" +
        randomHex(rand, 4) +
        "-4" +
        randomHex(rand, 3) +
        "-a" +
        randomHex(rand, 3) +
        "-" +
        randomHex(rand, 12);

      if (profile === "repetitive") {
        lines.push(exactPool[i % exactPool.length]);
      } else if (profile === "template_vars") {
        const mod = i % 5;
        if (mod === 0) {
          lines.push(`[${hh}:${mm}:${ss}] ERROR Connection timeout at server ${ip}`);
        } else if (mod === 1) {
          lines.push(
            `2026-12-20T${hh}:${mm}:${ss}Z INFO Request trace=${uuid} user=${1000 + (i % 250)} ip=${ip}`
          );
        } else if (mod === 2) {
          lines.push(
            `WARN Retry attempt=${1 + (i % 6)} on gateway 10.0.${i % 8}.${1 + (i % 30)} addr=0x${randomHex(rand, 6)}`
          );
        } else if (mod === 3) {
          lines.push(
            `[${hh}:${mm}:${ss}] INFO Auth token verified for session=${50000 + i} latency=${12 + (i % 85)}ms`
          );
        } else {
          lines.push(
            `Dec 20 ${hh}:${mm}:${ss} kernel_guard MemPagecheck block=0x${randomHex(rand, 8)} status=${200 + (i % 4)}`
          );
        }
      } else if (profile === "unique") {
        /* Completely unique alphabetic words with zero digits/timestamps so DR = 0.00% */
        lines.push(
          "AUDIT_" +
            randomAlphaWord(rand, 8) +
            " module_" +
            randomAlphaWord(rand, 7) +
            " event_" +
            randomAlphaWord(rand, 10) +
            " detail_" +
            randomAlphaWord(rand, 12) +
            " actor_" +
            randomAlphaWord(rand, 9)
        );
      } else {
        /* Mixed realistic server log: ~48% exact dup, ~47% template repeats, ~5% unique anomalies */
        const r = i % 20;
        if (r < 9) {
          lines.push("[10:00:00] INFO Healthcheck OK on cluster primary node");
        } else if (r < 14) {
          lines.push(`[${hh}:${mm}:${ss}] ERROR Connection timeout at server ${ip}`);
        } else if (r < 19) {
          lines.push(
            `2026-12-20T${hh}:${mm}:${ss}Z INFO Request trace=${uuid} user=${1000 + (i % 120)} ip=${ip}`
          );
        } else {
          lines.push(
            "FATAL Unhandled anomaly trace " +
              randomAlphaWord(rand, 11) +
              " inside subsystem_" +
              randomAlphaWord(rand, 7)
          );
        }
      }
    }

    return lines.join("\n") + "\n";
  }

  /* ==================== Browser UI Controller ==================== */

  function escapeHtml(str) {
    return str
      .replace(/&/g, "&amp;")
      .replace(/</g, "&lt;")
      .replace(/>/g, "&gt;")
      .replace(/"/g, "&quot;");
  }

  function renderHighlightedTemplateHtml(rawTemplate) {
    let html = "";
    const literalChunk = [];

    function flushLiterals() {
      if (literalChunk.length > 0) {
        html += escapeHtml(utf8Decode(new Uint8Array(literalChunk)));
        literalChunk.length = 0;
      }
    }

    for (let i = 0; i < rawTemplate.length; i++) {
      const b = rawTemplate.charCodeAt(i);
      if (b === SENTINEL_BYTE && i + 1 < rawTemplate.length) {
        const tag = rawTemplate.charCodeAt(++i);
        if (tag === PARAM_ESC_LITERAL) {
          literalChunk.push(SENTINEL_BYTE);
        } else {
          flushLiterals();
          let cls = "token-id";
          let label = "{ID}";
          if (tag === PARAM_TIME) {
            cls = "token-time";
            label = "{TIME}";
          } else if (tag === PARAM_IP) {
            cls = "token-ip";
            label = "{IP}";
          } else if (tag === PARAM_UUID) {
            cls = "token-uuid";
            label = "{UUID}";
          } else if (tag === PARAM_HEX) {
            cls = "token-hex";
            label = "{HEX}";
          }
          html += `<span class="token-pill ${cls} font-mono-code">${label}</span>`;
        }
      } else {
        literalChunk.push(b);
      }
    }
    flushLiterals();
    return html;
  }

  function formatBytes(n) {
    return n.toLocaleString("en-US") + " B";
  }

  const VERIFIED_CPP_BENCHMARKS = [
    {
      name: "01_highly_repetitive.log",
      profile: "repetitive",
      lines: 1600,
      rawSize: 114657,
      irSize: 2052,
      baseSize: 1839,
      baseCr: "62.35x",
      intelSize: 504,
      intelCr: "227.49x",
      dr: "99.63%",
      delta: "72.6% smaller than Raw LZ77",
      positive: true
    },
    {
      name: "02_template_variables.log",
      profile: "template_vars",
      lines: 1200,
      rawSize: 92591,
      irSize: 43791,
      baseSize: 20622,
      baseCr: "4.49x",
      intelSize: 20276,
      intelCr: "4.57x",
      dr: "99.17%",
      delta: "1.7% smaller than Raw LZ77",
      positive: true
    },
    {
      name: "03_mostly_unique.log",
      profile: "unique",
      lines: 400,
      rawSize: 35628,
      irSize: 36420,
      baseSize: 11850,
      baseCr: "3.01x",
      intelSize: 12923,
      intelCr: "2.76x",
      dr: "0.00%",
      delta: "+9.1% IR metadata overhead (SRS 9.4)",
      positive: false
    },
    {
      name: "04_mixed_realistic.log",
      profile: "mixed",
      lines: 2000,
      rawSize: 136368,
      irSize: 52294,
      baseSize: 19489,
      baseCr: "7.00x",
      intelSize: 18857,
      intelCr: "7.23x",
      dr: "94.80%",
      delta: "3.2% smaller than Raw LZ77",
      positive: true
    },
    {
      name: "TC-08 Stress (40,000 lines)",
      profile: "repetitive",
      lines: 3000,
      rawSize: 2236000,
      irSize: 43120,
      baseSize: 9814,
      baseCr: "227.84x",
      intelSize: 2664,
      intelCr: "839.34x",
      dr: "99.99%",
      delta: "99.88% space saved (124.8 MB/s C++)",
      positive: true
    }
  ];

  function initBrowserApp() {
    const state = {
      rawBytes: utf8Encode(SRS_EXAMPLE_TEXT),
      cleanArchiveBytes: null,
      activeArchiveBytes: null,
      tamperedOffset: -1,
      lastRestoredBytes: null,
      lastIntelResult: null,
      lastBaseResult: null,
      /* Tab 3 DSA Explorer State */
      dsaTable: new HashTable(16),
      dsaSlots: [],
      dsaStack: new Stack(),
      dsaHighlightBucket: -1
    };

    /* ---------- Global Live Action Feedback Toast ---------- */
    const toastBox = document.getElementById("global-action-toast");
    const toastText = document.getElementById("global-action-text");
    const toastTime = document.getElementById("global-action-time");

    function showActionToast(message, tone = "info") {
      if (!toastBox || !toastText) return;
      toastText.textContent = message;
      if (toastTime) {
        const now = new Date();
        toastTime.textContent = now.toLocaleTimeString();
      }
      let borderCls = "border-cyan-500/40 text-cyan-200";
      if (tone === "success") borderCls = "border-emerald-500/45 text-emerald-200";
      else if (tone === "warn") borderCls = "border-amber-500/45 text-amber-200";
      else if (tone === "error") borderCls = "border-rose-500/50 text-rose-200";
      toastBox.className =
        "rounded-xl bg-surface border px-4 py-2.5 flex items-center justify-between gap-3 text-xs font-mono-code toast-flash " +
        borderCls;
    }

    function bindClick(id, handler) {
      const el = document.getElementById(id);
      if (!el) {
        console.error("[ILCDE UI] Missing button element in DOM:", id);
        return;
      }
      el.addEventListener("click", (ev) => {
        ev.preventDefault();
        handler(ev);
      });
    }

    /* ---------- Accessible Tabs Setup ---------- */
    const tablist = document.getElementById("main-tablist");
    const tabs = Array.from(tablist.querySelectorAll('[role="tab"]'));
    const panels = tabs.map((tab) =>
      document.querySelector(`[role="tabpanel"][aria-labelledby="${tab.id}"]`)
    );

    function selectTab(targetTab, moveFocus = false) {
      for (let i = 0; i < tabs.length; i++) {
        const isSelected = tabs[i] === targetTab;
        tabs[i].setAttribute("aria-selected", isSelected ? "true" : "false");
        tabs[i].tabIndex = isSelected ? 0 : -1;

        if (panels[i]) {
          panels[i].hidden = !isSelected;
          panels[i].classList.toggle("is-hidden", !isSelected);
        }
      }
      if (moveFocus) targetTab.focus();
      try {
        if (typeof targetTab.scrollIntoView === "function") {
          targetTab.scrollIntoView({ block: "nearest", inline: "nearest" });
        }
      } catch (_e) {
        /* ignore in minimal test DOMs */
      }
    }

    tabs.forEach((tab) => {
      tab.addEventListener("click", (ev) => {
        ev.preventDefault();
        selectTab(tab, false);
        showActionToast("Switched view -> " + tab.textContent.trim(), "info");
      });
    });

    tablist.addEventListener("keydown", (e) => {
      const curIdx = tabs.indexOf(document.activeElement);
      if (curIdx === -1) return;
      let nextIdx = -1;
      if (e.key === "ArrowRight") nextIdx = (curIdx + 1) % tabs.length;
      else if (e.key === "ArrowLeft") nextIdx = (curIdx - 1 + tabs.length) % tabs.length;
      else if (e.key === "Home") nextIdx = 0;
      else if (e.key === "End") nextIdx = tabs.length - 1;
      if (nextIdx !== -1) {
        e.preventDefault();
        selectTab(tabs[nextIdx], true);
      }
    });

    /* IntersectionObserver scroll-fade fallback for tablist */
    try {
      if (
        typeof IntersectionObserver !== "undefined" &&
        typeof CSS !== "undefined" &&
        !CSS.supports("animation-timeline", "scroll()") &&
        tabs.length >= 2
      ) {
        const firstTab = tabs[0];
        const lastTab = tabs[tabs.length - 1];
        const obs = new IntersectionObserver(
          (entries) => {
            for (const entry of entries) {
              tablist.classList.toggle(
                entry.target === firstTab ? "more-start" : "more-end",
                entry.intersectionRatio < 1
              );
            }
          },
          { root: tablist, threshold: 1, rootMargin: "1px" }
        );
        obs.observe(firstTab);
        obs.observe(lastTab);
      }
    } catch (_e) {
      /* optional enhancement */
    }

    /* ---------- DOM Elements ---------- */
    const logInputArea = document.getElementById("log-input-area");
    const logInputMeta = document.getElementById("log-input-meta");

    function updateEditorMeta(rawU8) {
      const entries = parseBytesToEntries(rawU8);
      const endingsSet = new Set(entries.map((e) => lineEndingLabel(e.ending)));
      const endingSummary = endingsSet.size > 0 ? Array.from(endingsSet).join("/") : "EMPTY";
      logInputMeta.textContent = `${formatBytes(rawU8.length)} • ${entries.length.toLocaleString()} lines • ${endingSummary}`;
    }

    /* ---------- Compression Pipeline Execution & UI Render ---------- */
    function runFullPipeline(rawU8) {
      state.rawBytes = rawU8;
      updateEditorMeta(rawU8);

      const intel = compressRawBytesIntelligent(rawU8);
      const base = compressRawBytesBaseline(rawU8);
      state.lastIntelResult = intel;
      state.lastBaseResult = base;
      state.cleanArchiveBytes = new Uint8Array(intel.archiveBytes);
      state.activeArchiveBytes = new Uint8Array(intel.archiveBytes);
      state.tamperedOffset = -1;

      renderKpisAndStudio(intel, base);
      runInspectorDecompression(true);
    }

    function renderKpisAndStudio(intel, base) {
      document.getElementById("kpi-raw-size").textContent = formatBytes(intel.originalSize);
      document.getElementById("kpi-entry-count").textContent =
        `${intel.stream.totalEntries.toLocaleString()} log entries`;
      document.getElementById("kpi-ir-size").textContent = formatBytes(intel.irSize);
      document.getElementById("kpi-dedup-rate").textContent =
        `DR: ${intel.dedupRatePct.toFixed(2)}%`;

      document.getElementById("kpi-base-size").textContent = formatBytes(base.archiveTotalSize);
      document.getElementById("kpi-base-cr").textContent =
        `CR: ${base.compressionRatio.toFixed(2)}x`;

      document.getElementById("kpi-intel-size").textContent = formatBytes(intel.archiveTotalSize);
      document.getElementById("kpi-intel-cr").textContent =
        `CR: ${intel.compressionRatio.toFixed(2)}x`;

      document.getElementById("kpi-space-saved").textContent =
        `${intel.spaceSavedPct.toFixed(2)}%`;
      document.getElementById("kpi-templates-summary").textContent =
        `${intel.stream.templates.length} tpl • ${intel.stream.exactDupCount} exact dup`;

      const deltaBadge = document.getElementById("kpi-delta-badge");
      if (intel.originalSize === 0) {
        deltaBadge.textContent = "48 B Empty Flag";
        deltaBadge.className = "mt-1 text-sm font-bold font-mono-code text-slate-300";
      } else if (intel.archiveTotalSize <= base.archiveTotalSize) {
        const diff = base.archiveTotalSize - intel.archiveTotalSize;
        const pct = base.archiveTotalSize > 0 ? (100 * diff) / base.archiveTotalSize : 0;
        deltaBadge.textContent = `-${diff.toLocaleString()} B (${pct.toFixed(1)}% smaller)`;
        deltaBadge.className = "mt-1 text-sm font-bold font-mono-code text-emerald-300";
      } else {
        const diff = intel.archiveTotalSize - base.archiveTotalSize;
        const pct = base.archiveTotalSize > 0 ? (100 * diff) / base.archiveTotalSize : 0;
        deltaBadge.textContent = `+${diff.toLocaleString()} B (+${pct.toFixed(1)}% IR meta)`;
        deltaBadge.className = "mt-1 text-sm font-bold font-mono-code text-amber-300";
      }

      document.getElementById("pipeline-timing-badge").textContent =
        `ILCDE: ${intel.elapsedMs.toFixed(2)} ms • Baseline: ${base.elapsedMs.toFixed(2)} ms`;

      /* Funnel Bars */
      const maxBytes = Math.max(
        1,
        intel.originalSize,
        intel.irSize,
        base.archiveTotalSize,
        intel.archiveTotalSize
      );
      const stages = [
        {
          label: "1. Raw Input Log Bytes",
          bytes: intel.originalSize,
          sub: `${intel.stream.totalEntries.toLocaleString()} lines`,
          barClass: "bg-slate-400"
        },
        {
          label: "2. Deduplicated IR Stream (Pre-LZ77)",
          bytes: intel.irSize,
          sub: `Templates + 1-B Descriptors + Contiguous Params`,
          barClass: "bg-cyan-400/75"
        },
        {
          label: "3A. Baseline Archive (Raw LZ77 + 48 B Header)",
          bytes: base.archiveTotalSize,
          sub: `${base.compressionRatio.toFixed(2)}x (${base.spaceSavedPct.toFixed(1)}% saved)`,
          barClass: "bg-amber-400"
        },
        {
          label: "3B. Intelligent ILCDE Archive (Dedup + IR + LZ77 + 48 B Header)",
          bytes: intel.archiveTotalSize,
          sub: `${intel.compressionRatio.toFixed(2)}x (${intel.spaceSavedPct.toFixed(1)}% saved)`,
          barClass: "bg-emerald-400"
        }
      ];

      const funnelContainer = document.getElementById("funnel-bars-container");
      funnelContainer.innerHTML = stages
        .map((st) => {
          const widthPct = Math.max(1.5, Math.min(100, (st.bytes / maxBytes) * 100));
          return `
            <div class="space-y-1">
              <div class="flex items-center justify-between text-xs gap-2">
                <span class="font-medium text-slate-200">${escapeHtml(st.label)}</span>
                <span class="font-mono-code text-slate-300">${formatBytes(st.bytes)} <span class="text-slate-400">(${escapeHtml(st.sub)})</span></span>
              </div>
              <div class="h-2.5 w-full rounded-full bg-canvas border border-borderline overflow-hidden">
                <div class="funnel-bar-fill h-full rounded-full ${st.barClass}" style="width:${widthPct.toFixed(2)}%"></div>
              </div>
            </div>
          `;
        })
        .join("");

      /* Ranked Templates */
      const tplBadge = document.getElementById("template-count-badge");
      tplBadge.textContent = `${intel.rankedTemplates.length} Unique Template${intel.rankedTemplates.length === 1 ? "" : "s"}`;

      const tplList = document.getElementById("template-list-container");
      if (intel.rankedTemplates.length === 0) {
        tplList.innerHTML = `<div class="text-xs text-slate-400 italic py-3">Empty input (0 templates extracted).</div>`;
      } else {
        const showTpls = intel.rankedTemplates.slice(0, 30);
        tplList.innerHTML = showTpls
          .map(
            (item, rankIdx) => `
            <div class="rounded-lg bg-canvas border border-borderline px-3 py-2 flex items-start justify-between gap-3">
              <div class="text-xs font-mono-code text-slate-200 leading-relaxed break-all">
                <span class="text-cyan-300 font-bold mr-1.5">#${rankIdx + 1} T${item.templateId}</span>
                ${renderHighlightedTemplateHtml(item.rawTemplate)}
              </div>
              <span class="shrink-0 text-xs font-mono-code font-bold px-2 py-0.5 rounded bg-cyan-500/15 text-cyan-300 border border-cyan-500/30">
                ${item.count}x
              </span>
            </div>
          `
          )
          .join("");
      }

      /* Two-Tier Record Stream Preview */
      const totalRecs = intel.stream.records.length;
      const previewLimit = Math.min(35, totalRecs);
      document.getElementById("records-summary-badge").textContent =
        `Showing ${previewLimit} of ${totalRecs.toLocaleString()} records (${intel.stream.exactDupCount} Tier-1 EXACT_DUP, ${totalRecs - intel.stream.exactDupCount} Tier-2 TEMPLATE_INST)`;

      const tbody = document.getElementById("records-preview-tbody");
      if (totalRecs === 0) {
        tbody.innerHTML = `<tr><th scope="row">—</th><td colspan="4" class="text-slate-400">No records (0-byte empty input).</td></tr>`;
      } else {
        let rowsHtml = "";
        for (let i = 0; i < previewLimit; i++) {
          const rec = intel.stream.records[i];
          const tierBadge = rec.isExactDup
            ? `<span class="px-2 py-0.5 rounded text-[11px] font-mono-code bg-amber-500/15 text-amber-300 border border-amber-500/30">Tier-1 EXACT_DUP</span>`
            : `<span class="px-2 py-0.5 rounded text-[11px] font-mono-code bg-cyan-500/15 text-cyan-300 border border-cyan-500/30">Tier-2 TEMPLATE</span>`;
          const refLabel = rec.isExactDup ? `Line #${rec.refId}` : `T${rec.refId}`;
          const paramsArr = intel.stream.recordParamsView[i] || [];
          const paramsHtml = rec.isExactDup
            ? `<span class="text-slate-500 italic">(0 params — reuses Line #${rec.refId})</span>`
            : paramsArr.length === 0
              ? `<span class="text-slate-500">(static line)</span>`
              : paramsArr
                  .map(
                    (p) =>
                      `<code class="px-1.5 py-0.5 rounded bg-elevated border border-borderline text-[11px] font-mono-code text-slate-200 mr-1">${escapeHtml(utf8Decode(binaryStringToBytes(p)))}</code>`
                  )
                  .join("");

          rowsHtml += `
            <tr>
              <th scope="row" class="font-mono-code">#${i}</th>
              <td>${tierBadge}</td>
              <td class="font-mono-code text-cyan-200">${refLabel}</td>
              <td class="font-mono-code">${lineEndingLabel(rec.ending)}</td>
              <td>${paramsHtml}</td>
            </tr>
          `;
        }
        tbody.innerHTML = rowsHtml;
      }

      /* Contiguous Parameter Pool */
      document.getElementById("param-pool-count").textContent =
        `${intel.stream.paramPool.length.toLocaleString()} values`;
      const poolPreview = document.getElementById("param-pool-preview");
      const showParams = intel.stream.paramPool.slice(0, 60);
      if (showParams.length === 0) {
        poolPreview.innerHTML = `<span class="text-xs text-slate-500 italic">No variable parameters extracted.</span>`;
      } else {
        poolPreview.innerHTML = showParams
          .map(
            (p) =>
              `<span class="px-2 py-0.5 rounded bg-canvas border border-borderline text-[11px] font-mono-code text-cyan-200">${escapeHtml(utf8Decode(binaryStringToBytes(p)))}</span>`
          )
          .join("");
      }
    }

    /* ---------- Tab 2: 48-Byte Header Inspector, Dual Gates & Tamper Simulator ---------- */

    function renderHeaderAndHex(archiveU8) {
      const grid = document.getElementById("header-fields-grid");
      const hexPre = document.getElementById("hex-dump-view");

      if (!archiveU8 || archiveU8.length < 4) {
        grid.innerHTML = "";
        hexPre.textContent = "(no archive loaded)";
        return;
      }

      function sliceHex(start, len) {
        const end = Math.min(archiveU8.length, start + len);
        const parts = [];
        for (let i = start; i < end; i++) {
          parts.push(archiveU8[i].toString(16).padStart(2, "0").toUpperCase());
        }
        return parts.join(" ");
      }

      let hdr = null;
      try {
        hdr = parseArchiveHeader(archiveU8);
      } catch (_e) {
        hdr = null;
      }

      const dv =
        archiveU8.length >= ARCHIVE_HEADER_SIZE
          ? new DataView(archiveU8.buffer, archiveU8.byteOffset, archiveU8.byteLength)
          : null;

      const fields = dv
        ? [
            {
              off: "0x00 (4 B)",
              name: "magic",
              hex: sliceHex(0, 4),
              val: `"${String.fromCharCode(archiveU8[0], archiveU8[1], archiveU8[2], archiveU8[3])}"`
            },
            {
              off: "0x04 (1 B)",
              name: "version",
              hex: sliceHex(4, 1),
              val: `v${archiveU8[4]}`
            },
            {
              off: "0x05 (1 B)",
              name: "flags",
              hex: sliceHex(5, 1),
              val:
                (archiveU8[5] & 1 ? "INTELLIGENT" : "BASELINE") +
                (archiveU8[5] & 2 ? " | EMPTY" : "")
            },
            {
              off: "0x06 (2 B)",
              name: "reserved",
              hex: sliceHex(6, 2),
              val: `${dv.getUint16(6, true)}`
            },
            {
              off: "0x08 (8 B)",
              name: "original_size",
              hex: sliceHex(8, 8),
              val: formatBytes(readU64LE(dv, 8))
            },
            {
              off: "0x10 (8 B)",
              name: "entry_count",
              hex: sliceHex(16, 8),
              val: `${readU64LE(dv, 16).toLocaleString()} lines`
            },
            {
              off: "0x18 (8 B)",
              name: "ir_size",
              hex: sliceHex(24, 8),
              val: formatBytes(readU64LE(dv, 24))
            },
            {
              off: "0x20 (8 B)",
              name: "compressed_size",
              hex: sliceHex(32, 8),
              val: formatBytes(readU64LE(dv, 32))
            },
            {
              off: "0x28 (4 B)",
              name: "original_crc32",
              hex: sliceHex(40, 4),
              val: formatHex32(dv.getUint32(40, true))
            },
            {
              off: "0x2C (4 B)",
              name: "payload_crc32",
              hex: sliceHex(44, 4),
              val: formatHex32(dv.getUint32(44, true))
            }
          ]
        : [];

      grid.innerHTML = fields
        .map(
          (f) => `
          <div class="rounded-lg bg-canvas border border-borderline p-2.5 text-xs font-mono-code">
            <div class="flex items-center justify-between text-[11px] text-slate-400">
              <span>${f.off}</span>
              <span class="text-cyan-300 font-semibold">${f.name}</span>
            </div>
            <div class="text-slate-100 font-bold mt-0.5">${escapeHtml(f.val)}</div>
            <div class="text-[10px] text-slate-500 mt-0.5 truncate">${f.hex}</div>
          </div>
        `
        )
        .join("");

      /* Hex Dump (first 128 bytes) */
      const limit = Math.min(archiveU8.length, 128);
      document.getElementById("hex-dump-caption").textContent =
        `Showing ${limit} of ${archiveU8.length.toLocaleString()} B` +
        (hdr ? "" : " (HEADER INVALID)");

      let hexLines = "";
      for (let row = 0; row < limit; row += 16) {
        const offStr = row.toString(16).padStart(4, "0").toUpperCase();
        let hexPart = "";
        let ascPart = "";
        for (let col = 0; col < 16; col++) {
          const idx = row + col;
          if (idx < limit) {
            const b = archiveU8[idx];
            const h = b.toString(16).padStart(2, "0").toUpperCase();
            if (idx === state.tamperedOffset) {
              hexPart += `<span class="bg-rose-500 text-slate-950 font-bold px-0.5 rounded">${h}</span> `;
            } else if (idx < ARCHIVE_HEADER_SIZE) {
              hexPart += `<span class="text-cyan-300">${h}</span> `;
            } else {
              hexPart += `${h} `;
            }
            ascPart += b >= 32 && b <= 126 ? escapeHtml(String.fromCharCode(b)) : ".";
          } else {
            hexPart += "   ";
          }
        }
        hexLines += `<span class="text-slate-500">${offStr}:</span> ${hexPart} <span class="text-slate-400">|${ascPart}|</span>\n`;
      }
      hexPre.innerHTML = hexLines;
    }

    function setGateCardState(cardId, statusId, detailId, passed, labelText, detailText) {
      const card = document.getElementById(cardId);
      const st = document.getElementById(statusId);
      const det = document.getElementById(detailId);
      card.className =
        "rounded-xl bg-surface p-4 space-y-1.5 border " +
        (passed ? "border-emerald-500/40" : "border-rose-500/50");
      st.className =
        "text-xs font-mono-code font-bold px-2 py-0.5 rounded " +
        (passed ? "bg-emerald-500/15 text-emerald-300" : "bg-rose-500/20 text-rose-300");
      st.textContent = labelText;
      det.textContent = detailText;
    }

    function runInspectorDecompression(compareAgainstStudioRaw = true) {
      if (!state.activeArchiveBytes) return;
      renderHeaderAndHex(state.activeArchiveBytes);

      const restoredPre = document.getElementById("restored-output-preview");
      const restoredMeta = document.getElementById("restored-meta-label");

      try {
        const res = decompressArchiveBytes(state.activeArchiveBytes);
        state.lastRestoredBytes = res.restoredBytes;

        setGateCardState(
          "gate1-card",
          "gate1-status",
          "gate1-detail",
          true,
          "PASS",
          `Magic "ILCD", v${res.header.version}, Payload CRC32 ${formatHex32(res.header.payloadCrc32)} verified.`
        );
        setGateCardState(
          "gate2-card",
          "gate2-status",
          "gate2-detail",
          true,
          "PASS",
          `Restored ${formatBytes(res.restoredBytes.length)}, ${res.header.entryCount.toLocaleString()} lines, CRC32 ${formatHex32(res.header.originalCrc32)} OK.`
        );

        const restHash = sha256HexSync(res.restoredBytes);
        const origHash = compareAgainstStudioRaw ? sha256HexSync(state.rawBytes) : restHash;

        document.getElementById("sha256-orig").textContent = origHash;
        document.getElementById("sha256-restored").textContent = restHash;

        const match = origHash === restHash;
        const shaCard = document.getElementById("sha256-card");
        const shaBadge = document.getElementById("sha256-badge");
        shaCard.className =
          "rounded-xl bg-surface p-4 space-y-1.5 border " +
          (match ? "border-emerald-500/40" : "border-rose-500/50");
        shaBadge.className =
          "text-xs font-mono-code font-bold px-2 py-0.5 rounded " +
          (match ? "bg-emerald-500/15 text-emerald-300" : "bg-rose-500/20 text-rose-300");
        shaBadge.textContent = compareAgainstStudioRaw
          ? match
            ? "0-BYTE DELTA MATCH"
            : "MISMATCH"
          : "ARCHIVE VERIFIED";

        const decodedText = utf8Decode(res.restoredBytes);
        const previewSlice =
          decodedText.length > 4000
            ? decodedText.slice(0, 4000) + "\n... [preview truncated — full restored file verified]"
            : decodedText;
        restoredPre.textContent = previewSlice || "(0-byte empty file restored cleanly)";
        restoredMeta.textContent = `${formatBytes(res.restoredBytes.length)} restored in ${res.elapsedMs.toFixed(2)} ms`;
      } catch (err) {
        state.lastRestoredBytes = null;
        const failedGate = err.gate === 2 ? 2 : 1;
        if (failedGate === 1) {
          setGateCardState("gate1-card", "gate1-status", "gate1-detail", false, "REJECTED", err.message);
          setGateCardState(
            "gate2-card",
            "gate2-status",
            "gate2-detail",
            false,
            "BLOCKED",
            "Aborted before unpack — zero corrupt bytes written (NFR-07)."
          );
        } else {
          setGateCardState("gate1-card", "gate1-status", "gate1-detail", true, "PASS", "Header & Payload CRC32 passed.");
          setGateCardState("gate2-card", "gate2-status", "gate2-detail", false, "REJECTED", err.message);
        }

        const shaCard = document.getElementById("sha256-card");
        const shaBadge = document.getElementById("sha256-badge");
        shaCard.className = "rounded-xl bg-surface p-4 space-y-1.5 border border-rose-500/50";
        shaBadge.className = "text-xs font-mono-code font-bold px-2 py-0.5 rounded bg-rose-500/20 text-rose-300";
        shaBadge.textContent = "CORRUPTION CAUGHT";
        document.getElementById("sha256-restored").textContent = "(blocked by integrity gate)";
        restoredPre.textContent = `[ERROR] ${err.message}\nOutput write aborted safely per SRS NFR-07 / TC-06.`;
        restoredMeta.textContent = "Decompression rejected";
      }
    }

    /* ---------- Tab 3: Live DSA Operations Explorer ---------- */

    function dsaInsertLine(lineStr) {
      const trimmed = lineStr.replace(/\r$/, "");
      if (!trimmed.trim()) return null;
      const rawEntry = {
        content: bytesToBinaryString(utf8Encode(trimmed)),
        ending: LE_LF
      };
      const norm = normalizeEntry(rawEntry);
      const hit = state.dsaTable.tryGet(norm.normalizedTemplate);

      if (hit.found) {
        const slot = state.dsaSlots[hit.value];
        slot.frequency += 1;
        state.dsaHighlightBucket = hit.bucketIndex;
        state.dsaStack.push(`INCREMENT T${slot.id} (-> ${slot.frequency}x)`);
        return { isNew: false, slot, norm, bucketIndex: hit.bucketIndex };
      }

      const newId = state.dsaSlots.length;
      const ins = state.dsaTable.insertOrAssign(norm.normalizedTemplate, newId);
      const slot = {
        id: newId,
        normalizedKey: norm.normalizedTemplate,
        displayText: formatTemplateForDisplay(norm.normalizedTemplate),
        frequency: 1,
        hash64: ins.hash,
        active: true
      };
      state.dsaSlots.push(slot);
      state.dsaHighlightBucket = ins.bucketIndex;
      state.dsaStack.push(`INSERT T${newId} (Bucket B${ins.bucketIndex})`);
      return { isNew: true, slot, norm, bucketIndex: ins.bucketIndex };
    }

    function renderDsaExplorer(statusMessage, isError = false) {
      const banner = document.getElementById("dsa-status-banner");
      if (statusMessage) {
        banner.textContent = statusMessage;
        banner.className =
          "rounded-lg bg-canvas px-3.5 py-2.5 text-xs font-mono-code border " +
          (isError ? "border-rose-500/50 text-rose-300" : "border-cyan-500/40 text-cyan-200");
      }

      const activeCount = state.dsaTable.size();
      const bCount = state.dsaTable.bucketCount();
      const usedB = state.dsaTable.nonEmptyBucketCount();
      const lf = bCount > 0 ? activeCount / bCount : 0;
      let deletedSlots = 0;
      for (let i = 0; i < state.dsaSlots.length; i++) {
        if (!state.dsaSlots[i].active) deletedSlots++;
      }

      document.getElementById("dsa-stat-active").textContent = String(activeCount);
      document.getElementById("dsa-stat-buckets").textContent = String(bCount);
      document.getElementById("dsa-stat-used").textContent = String(usedB);
      document.getElementById("dsa-stat-load").textContent = lf.toFixed(4);
      document.getElementById("dsa-stat-deleted").textContent = String(deletedSlots);

      /* Buckets Grid */
      const bucketsGrid = document.getElementById("dsa-buckets-grid");
      let bHtml = "";
      for (let b = 0; b < bCount; b++) {
        const list = state.dsaTable.buckets[b];
        const isHi = b === state.dsaHighlightBucket;
        const nodes = [];
        let curr = list.head;
        while (curr) {
          const tid = curr.value.value;
          const slot = state.dsaSlots[tid];
          nodes.push(
            `<span class="inline-flex items-center px-1.5 py-0.5 rounded bg-cyan-500/15 text-cyan-200 border border-cyan-500/30 text-[11px]">T${tid} (${slot.frequency}x)</span>`
          );
          curr = curr.next;
        }
        bHtml += `
          <div class="rounded-lg bg-canvas border border-borderline p-2.5 text-xs font-mono-code ${isHi ? "bucket-highlight" : ""}">
            <div class="flex items-center justify-between text-[11px] text-slate-400 mb-1">
              <span class="font-bold ${list.length > 0 ? "text-cyan-300" : "text-slate-500"}">B${String(b).padStart(2, "0")}</span>
              <span>chain: ${list.length}</span>
            </div>
            <div class="flex flex-wrap items-center gap-1 min-h-[1.35rem]">
              ${nodes.length > 0 ? nodes.join('<span class="text-slate-500">-&gt;</span>') : '<span class="text-[11px] text-slate-600">nullptr</span>'}
            </div>
          </div>
        `;
      }
      bucketsGrid.innerHTML = bHtml;

      /* MergeSort Ranked Active Templates */
      const activeItems = state.dsaSlots.filter((s) => s.active);
      const ranked = mergeSort(activeItems, (a, b) => {
        if (a.frequency !== b.frequency) return b.frequency - a.frequency;
        return a.id - b.id;
      });

      const rankedEl = document.getElementById("dsa-ranked-list");
      if (ranked.length === 0) {
        rankedEl.innerHTML = `<div class="text-slate-500 italic">Dictionary is empty.</div>`;
      } else {
        rankedEl.innerHTML = ranked
          .map(
            (s, i) => `
            <div class="rounded bg-canvas border border-borderline px-2.5 py-1.5 flex items-center justify-between gap-2">
              <span class="truncate text-slate-200"><strong class="text-cyan-300">${i + 1}. T${s.id}</strong> ${escapeHtml(s.displayText)}</span>
              <span class="shrink-0 px-1.5 py-0.5 rounded bg-cyan-500/15 text-cyan-300 font-bold">${s.frequency}x</span>
            </div>
          `
          )
          .join("");
      }

      /* LIFO Stack Action Log */
      const stackEl = document.getElementById("dsa-stack-list");
      const topActions = state.dsaStack.toArrayTopFirst(8);
      stackEl.innerHTML =
        topActions.length === 0
          ? `<div class="text-slate-500 italic">No operations pushed yet.</div>`
          : topActions
              .map(
                (act, idx) =>
                  `<div class="rounded bg-canvas border border-borderline px-2.5 py-1 flex items-center justify-between"><span>${escapeHtml(act)}</span><span class="text-[10px] text-slate-500">${idx === 0 ? "TOP" : ""}</span></div>`
              )
              .join("");
    }

    function seedDsaExplorer() {
      state.dsaTable = new HashTable(16);
      state.dsaSlots = [];
      state.dsaStack = new Stack();
      state.dsaHighlightBucket = -1;
      dsaInsertLine("[10:01:00] ERROR Connection timeout at server 192.168.1.10");
      dsaInsertLine("[10:02:00] ERROR Connection timeout at server 192.168.1.11");
      dsaInsertLine("[10:03:00] INFO User login succeeded for id 42");
      renderDsaExplorer(
        "Pre-loaded 3 sample lines -> 2 active templates (T0 [2x], T1 [1x]). Try Search, Insert, Update, or Delete!"
      );
    }

    /* ---------- Tab 4: Benchmark Matrix Render ---------- */

    function renderBenchmarkTable(rows) {
      const tbody = document.getElementById("live-bench-tbody");
      tbody.innerHTML = rows
        .map(
          (r) => `
          <tr>
            <th scope="row">
              <div class="flex items-center justify-between gap-2">
                <span>${escapeHtml(r.name)}</span>
                <button
                  type="button"
                  data-bench-profile="${r.profile}"
                  data-bench-lines="${Math.min(r.lines, 1600)}"
                  class="bench-load-btn px-2 py-0.5 rounded text-[10px] font-sans font-semibold bg-cyan-500/15 hover:bg-cyan-500/25 text-cyan-300 border border-cyan-500/30"
                >
                  Load in Studio
                </button>
              </div>
            </th>
            <td>${formatBytes(r.rawSize)}</td>
            <td>${formatBytes(r.irSize)}</td>
            <td class="text-amber-300">${formatBytes(r.baseSize)} (${r.baseCr})</td>
            <td class="text-cyan-300 font-bold">${formatBytes(r.intelSize)} (${r.intelCr})</td>
            <td>${r.dr}</td>
            <td class="${r.positive ? "text-emerald-300" : "text-amber-300"} font-semibold">${escapeHtml(r.delta)}</td>
          </tr>
        `
        )
        .join("");

      tbody.querySelectorAll(".bench-load-btn").forEach((btn) => {
        btn.addEventListener("click", (ev) => {
          ev.preventDefault();
          const prof = btn.getAttribute("data-bench-profile");
          const cnt = Number(btn.getAttribute("data-bench-lines")) || 1000;
          const text = generateSyntheticLogs(prof, cnt);
          logInputArea.value = text;
          runFullPipeline(utf8Encode(text));
          selectTab(document.getElementById("tab-studio"), true);
          showActionToast(
            `Loaded '${prof}' (${cnt.toLocaleString()} lines) -> ${formatBytes(state.lastIntelResult.originalSize)} compressed to ${formatBytes(state.lastIntelResult.archiveTotalSize)} (${state.lastIntelResult.compressionRatio.toFixed(2)}x).`,
            "success"
          );
        });
      });
    }

    /* ---------- Wire Event Listeners (1:1 Aligned with web/index.html) ---------- */

    bindClick("btn-load-srs", () => {
      logInputArea.value = SRS_EXAMPLE_TEXT;
      runFullPipeline(utf8Encode(SRS_EXAMPLE_TEXT));
      showActionToast(
        `Loaded SRS 4-Line Example -> ${formatBytes(state.lastIntelResult.originalSize)} compressed to ${formatBytes(state.lastIntelResult.archiveTotalSize)} (${state.lastIntelResult.compressionRatio.toFixed(2)}x, DR=${state.lastIntelResult.dedupRatePct.toFixed(2)}%).`,
        "success"
      );
    });

    bindClick("btn-generate-logs", () => {
      const profileEl = document.getElementById("gen-profile");
      const linesEl = document.getElementById("gen-lines");
      const profile = profileEl ? profileEl.value : "mixed";
      const lines = (linesEl && Number(linesEl.value)) || 1000;
      const generated = generateSyntheticLogs(profile, lines);
      logInputArea.value = generated;
      runFullPipeline(utf8Encode(generated));
      showActionToast(
        `Generated ${lines.toLocaleString()} '${profile}' lines (${formatBytes(state.lastIntelResult.originalSize)}) -> ILCDE ${formatBytes(state.lastIntelResult.archiveTotalSize)} (${state.lastIntelResult.compressionRatio.toFixed(2)}x) vs Raw LZ77 ${formatBytes(state.lastBaseResult.archiveTotalSize)}.`,
        "success"
      );
    });

    const fileUploadLogInput = document.getElementById("file-upload-log");
    bindClick("btn-upload-log", () => {
      if (fileUploadLogInput) fileUploadLogInput.click();
    });

    if (fileUploadLogInput) {
      fileUploadLogInput.addEventListener("change", (e) => {
        const file = e.target.files && e.target.files[0];
        if (!file) return;
        const reader = new FileReader();
        reader.onload = () => {
          const u8 = new Uint8Array(reader.result);
          logInputArea.value = utf8Decode(u8);
          runFullPipeline(u8);
          showActionToast(
            `Uploaded '${file.name}' (${formatBytes(u8.length)}) -> ILCDE ${formatBytes(state.lastIntelResult.archiveTotalSize)} (${state.lastIntelResult.compressionRatio.toFixed(2)}x).`,
            "success"
          );
        };
        reader.readAsArrayBuffer(file);
        e.target.value = "";
      });
    }

    logInputArea.addEventListener("input", () => {
      updateEditorMeta(utf8Encode(logInputArea.value));
    });

    bindClick("btn-compress-now", () => {
      const raw = utf8Encode(logInputArea.value);
      runFullPipeline(raw);
      showActionToast(
        `Compressed ${state.lastIntelResult.stream.totalEntries.toLocaleString()} lines (${formatBytes(raw.length)}) -> ${formatBytes(state.lastIntelResult.archiveTotalSize)} (${state.lastIntelResult.compressionRatio.toFixed(2)}x, ${state.lastIntelResult.spaceSavedPct.toFixed(2)}% saved).`,
        "success"
      );
    });

    function triggerDownload(u8, filename) {
      const blob = new Blob([u8], { type: "application/octet-stream" });
      const url = URL.createObjectURL(blob);
      const a = document.createElement("a");
      a.href = url;
      a.download = filename;
      document.body.appendChild(a);
      a.click();
      a.remove();
      setTimeout(() => URL.revokeObjectURL(url), 1000);
    }

    bindClick("btn-download-ilcde", () => {
      if (state.cleanArchiveBytes) {
        triggerDownload(state.cleanArchiveBytes, "compressed_output.ilcde");
        showActionToast(
          `Downloaded 'compressed_output.ilcde' (${formatBytes(state.cleanArchiveBytes.length)}) — compatible with bin/ilcde.exe.`,
          "success"
        );
      }
    });

    /* Tab 2 Listeners */
    bindClick("btn-decompress-active", () => {
      const compareStudio =
        state.activeArchiveBytes === state.cleanArchiveBytes || state.tamperedOffset !== -1;
      runInspectorDecompression(compareStudio);
      if (state.lastRestoredBytes) {
        showActionToast(
          `Decompressed & verified ${formatBytes(state.lastRestoredBytes.length)} — Gate 1, Gate 2 & SHA-256 PASS.`,
          "success"
        );
      } else {
        showActionToast("Integrity Gate rejected corrupted .ilcde archive (TC-06).", "error");
      }
    });

    bindClick("btn-simulate-corrupt", () => {
      if (!state.cleanArchiveBytes) return;
      const copy = new Uint8Array(state.cleanArchiveBytes);
      const targetIdx = copy.length > ARCHIVE_HEADER_SIZE ? ARCHIVE_HEADER_SIZE : 0;
      copy[targetIdx] ^= 0xff;
      state.activeArchiveBytes = copy;
      state.tamperedOffset = targetIdx;
      runInspectorDecompression(true);
      showActionToast(
        `Simulated 1-byte tamper at offset 0x${targetIdx.toString(16).padStart(4, "0").toUpperCase()} — Gate 1 caught payload CRC32 mismatch!`,
        "error"
      );
    });

    bindClick("btn-restore-clean", () => {
      if (!state.cleanArchiveBytes) return;
      state.activeArchiveBytes = new Uint8Array(state.cleanArchiveBytes);
      state.tamperedOffset = -1;
      runInspectorDecompression(true);
      showActionToast("Restored clean .ilcde archive — Gate 1, Gate 2 & SHA-256 PASS.", "success");
    });

    const fileUploadIlcdeInput = document.getElementById("file-upload-ilcde");
    bindClick("btn-upload-ilcde", () => {
      if (fileUploadIlcdeInput) fileUploadIlcdeInput.click();
    });

    if (fileUploadIlcdeInput) {
      fileUploadIlcdeInput.addEventListener("change", (e) => {
        const file = e.target.files && e.target.files[0];
        if (!file) return;
        const reader = new FileReader();
        reader.onload = () => {
          state.activeArchiveBytes = new Uint8Array(reader.result);
          state.tamperedOffset = -1;
          runInspectorDecompression(false);
          if (state.lastRestoredBytes) {
            showActionToast(
              `Opened & verified '${file.name}' (${formatBytes(state.activeArchiveBytes.length)} -> ${formatBytes(state.lastRestoredBytes.length)}).`,
              "success"
            );
          } else {
            showActionToast(`Rejected invalid/corrupted archive '${file.name}'.`, "error");
          }
        };
        reader.readAsArrayBuffer(file);
        e.target.value = "";
      });
    }

    bindClick("btn-download-restored", () => {
      if (state.lastRestoredBytes) {
        triggerDownload(state.lastRestoredBytes, "restored_output.log");
        showActionToast(
          `Downloaded 'restored_output.log' (${formatBytes(state.lastRestoredBytes.length)}).`,
          "success"
        );
      } else {
        showActionToast("Cannot download restored log while archive is corrupted — click Reset Clean Archive first.", "warn");
      }
    });

    /* Tab 3 DSA Listeners */
    bindClick("btn-dsa-insert", () => {
      const inputVal = document.getElementById("dsa-log-input").value;
      const res = dsaInsertLine(inputVal);
      if (!res) {
        renderDsaExplorer("[Invalid input] Log line cannot be empty.", true);
        showActionToast("DSA Insert rejected empty log line.", "warn");
        return;
      }
      const paramsStr =
        res.norm.params.length === 0
          ? "(none)"
          : res.norm.params.map((p) => `[${utf8Decode(binaryStringToBytes(p))}]`).join(", ");
      const msg = `${res.isNew ? "[INSERTED]" : "[INCREMENTED]"} T${res.slot.id} (Count=${res.slot.frequency}, Bucket=B${String(res.bucketIndex).padStart(2, "0")}, FNV-1a=${formatHex64(res.slot.hash64)}) | Params: ${paramsStr}`;
      renderDsaExplorer(msg);
      showActionToast(msg, "success");
    });

    bindClick("btn-dsa-search", () => {
      const inputVal = document.getElementById("dsa-log-input").value.replace(/\r$/, "");
      if (!inputVal.trim()) {
        renderDsaExplorer("[Invalid input] Enter a log line to search.", true);
        showActionToast("DSA Search requires a non-empty log line.", "warn");
        return;
      }
      const norm = normalizeEntry({
        content: bytesToBinaryString(utf8Encode(inputVal)),
        ending: LE_LF
      });
      const hit = state.dsaTable.tryGet(norm.normalizedTemplate);
      state.dsaHighlightBucket = hit.bucketIndex;
      if (hit.found) {
        const slot = state.dsaSlots[hit.value];
        const msg = `[FOUND] Template T${slot.id} in Bucket B${String(hit.bucketIndex).padStart(2, "0")} | Frequency=${slot.frequency}x | FNV-1a=${formatHex64(hit.hash)} | "${slot.displayText}"`;
        renderDsaExplorer(msg);
        showActionToast(msg, "success");
      } else {
        const msg = `[Not Found] No active template matches "${formatTemplateForDisplay(norm.normalizedTemplate)}" (probed Bucket B${String(hit.bucketIndex).padStart(2, "0")}, FNV-1a=${formatHex64(hit.hash)}).`;
        renderDsaExplorer(msg, true);
        showActionToast(msg, "warn");
      }
    });

    bindClick("btn-dsa-update", () => {
      const tid = Number(document.getElementById("dsa-target-id").value);
      const newFreq = Number(document.getElementById("dsa-update-freq").value);
      if (!Number.isInteger(tid) || tid < 0 || tid >= state.dsaSlots.length) {
        const msg = `[Invalid ID] Enter an existing Template ID (0..${Math.max(0, state.dsaSlots.length - 1)}).`;
        renderDsaExplorer(msg, true);
        showActionToast(msg, "warn");
        return;
      }
      const slot = state.dsaSlots[tid];
      if (!slot.active) {
        const msg = `[Not Found] Template T${tid} was deleted and is inactive.`;
        renderDsaExplorer(msg, true);
        showActionToast(msg, "warn");
        return;
      }
      if (!Number.isInteger(newFreq) || newFreq < 1 || newFreq > 1000000) {
        const msg = "[Invalid Frequency] Enter an integer between 1 and 1,000,000.";
        renderDsaExplorer(msg, true);
        showActionToast(msg, "warn");
        return;
      }
      const oldFreq = slot.frequency;
      slot.frequency = newFreq;
      state.dsaHighlightBucket = state.dsaTable.bucketIndexForHash(slot.hash64);
      state.dsaStack.push(`UPDATE T${tid} (${oldFreq} -> ${newFreq})`);
      const msg = `[UPDATED] Template T${tid} frequency changed: ${oldFreq} -> ${newFreq}.`;
      renderDsaExplorer(msg);
      showActionToast(msg, "success");
    });

    bindClick("btn-dsa-delete", () => {
      const tid = Number(document.getElementById("dsa-target-id").value);
      if (!Number.isInteger(tid) || tid < 0 || tid >= state.dsaSlots.length) {
        const msg = `[Invalid ID] Enter an existing Template ID (0..${Math.max(0, state.dsaSlots.length - 1)}).`;
        renderDsaExplorer(msg, true);
        showActionToast(msg, "warn");
        return;
      }
      const slot = state.dsaSlots[tid];
      if (!slot.active) {
        const msg = `[Not Found] Template T${tid} is already deleted.`;
        renderDsaExplorer(msg, true);
        showActionToast(msg, "warn");
        return;
      }
      const res = state.dsaTable.erase(slot.normalizedKey);
      slot.active = false;
      state.dsaHighlightBucket = res.bucketIndex;
      state.dsaStack.push(`DELETE T${tid} (unlinked from B${res.bucketIndex})`);
      const msg = `[DELETED] Template T${tid} unlinked from Bucket B${String(res.bucketIndex).padStart(2, "0")} LinkedList chain.`;
      renderDsaExplorer(msg);
      showActionToast(msg, "success");
    });

    bindClick("btn-dsa-load-queue", () => {
      const entries = parseBytesToEntries(state.rawBytes);
      const q = new Queue(Math.max(16, entries.length));
      for (let i = 0; i < entries.length; i++) q.enqueue(entries[i]);

      let newCount = 0;
      let repCount = 0;
      while (!q.empty()) {
        const item = q.dequeue();
        const textLine = utf8Decode(binaryStringToBytes(item.content));
        const res = dsaInsertLine(textLine);
        if (res) {
          if (res.isNew) newCount++;
          else repCount++;
        }
      }
      state.dsaStack.push(`QUEUE LOAD (${entries.length} lines)`);
      const msg = `[LOADED VIA FIFO QUEUE] Streamed ${entries.length.toLocaleString()} lines -> ${newCount} new templates, ${repCount} template repeats.`;
      renderDsaExplorer(msg);
      showActionToast(msg, "success");
    });

    bindClick("btn-dsa-reset", () => {
      state.dsaTable = new HashTable(16);
      state.dsaSlots = [];
      state.dsaStack = new Stack();
      state.dsaHighlightBucket = -1;
      const msg = "Dictionary reset — 0 active entries across 16 buckets.";
      renderDsaExplorer(msg);
      showActionToast(msg, "info");
    });

    /* Tab 4 Live Browser Benchmark Runner */
    bindClick("btn-run-browser-bench", () => {
      const t0 = nowMs();
      const specs = [
        { name: "Live Synthetic 01 — Repetitive (1,600 lines)", profile: "repetitive", lines: 1600 },
        { name: "Live Synthetic 02 — Template Vars (1,200 lines)", profile: "template_vars", lines: 1200 },
        { name: "Live Synthetic 03 — Unique 0% Dedup (400 lines)", profile: "unique", lines: 400 },
        { name: "Live Synthetic 04 — Mixed Realistic (2,000 lines)", profile: "mixed", lines: 2000 }
      ];

      const liveRows = specs.map((sp) => {
        const u8 = utf8Encode(generateSyntheticLogs(sp.profile, sp.lines));
        const intel = compressRawBytesIntelligent(u8);
        const base = compressRawBytesBaseline(u8);
        const dec = decompressArchiveBytes(intel.archiveBytes);
        const exact = sha256HexSync(u8) === sha256HexSync(dec.restoredBytes);
        const positive = intel.archiveTotalSize <= base.archiveTotalSize;
        const diffPct = Math.abs(
          (100 * (base.archiveTotalSize - intel.archiveTotalSize)) / base.archiveTotalSize
        );
        return {
          name: sp.name,
          profile: sp.profile,
          lines: sp.lines,
          rawSize: intel.originalSize,
          irSize: intel.irSize,
          baseSize: base.archiveTotalSize,
          baseCr: `${base.compressionRatio.toFixed(2)}x`,
          intelSize: intel.archiveTotalSize,
          intelCr: `${intel.compressionRatio.toFixed(2)}x`,
          dr: `${intel.dedupRatePct.toFixed(2)}%`,
          delta:
            (positive
              ? `${diffPct.toFixed(1)}% smaller than Raw LZ77`
              : `+${diffPct.toFixed(1)}% IR metadata overhead`) + (exact ? " • PASS" : " • FAIL"),
          positive
        };
      });

      renderBenchmarkTable(liveRows);
      showActionToast(
        `Completed live 4-profile browser benchmark (5,200 total lines compressed, decompressed & SHA-256 verified) in ${(nowMs() - t0).toFixed(1)} ms.`,
        "success"
      );
    });

    /* Initial Boot */
    renderBenchmarkTable(VERIFIED_CPP_BENCHMARKS);
    seedDsaExplorer();
    runFullPipeline(utf8Encode(SRS_EXAMPLE_TEXT));
  }

  if (typeof window !== "undefined" && typeof document !== "undefined") {
    if (document.readyState === "loading") {
      document.addEventListener("DOMContentLoaded", initBrowserApp);
    } else {
      initBrowserApp();
    }
  }

  if (typeof module !== "undefined" && module.exports) {
    module.exports = {
      compressRawBytesIntelligent,
      compressRawBytesBaseline,
      decompressArchiveBytes,
      sha256HexSync,
      computeCrc32,
      generateSyntheticLogs,
      initBrowserApp
    };
  }
})();
