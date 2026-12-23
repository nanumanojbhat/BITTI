'use strict'
// 4 bytes to dotted text. Nothing else of the original is used.
exports.toString = function (buf, offset, length) {
  offset = offset >>> 0
  if ((length || buf.length - offset) !== 4) throw new Error('IPv4 only')
  return Array.from(buf.subarray(offset, offset + 4)).join('.')
}
