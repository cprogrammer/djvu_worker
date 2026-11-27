# djvu_worker protocol, version 1

`djvu_worker` reads one DjVu document per run and writes what it holds to stdout as framed records. A host starts it
as a process: it links nothing of DjVuLibre, and a crash or a hang on a hostile file ends that process only.

## Command line

```
djvu_worker [--attribs] [--text N] [--pages N] [--box WxH] [--max-size N] [--timeout S] <file | ->
djvu_worker --version          prints "djvu_worker <version> protocol <protocol version>"
```

The input is the last argument: a file path, or `-` to read the document from stdin. On Windows the arguments are
UTF-16 (`wmain`), elsewhere the path is passed as the bytes the file system uses.

| option | meaning | default |
|---|---|---|
| `--attribs` | write the attributes | off |
| `--text N` | write the text layer, at most N bytes of UTF-8 (0 = off; N up to 2^32-1) | 0 |
| `--pages N` | render the first N pages (0 to 10000) | 0 |
| `--box WxH` | fit each rendered page into W x H pixels, keeping its aspect, never enlarged; 0 = no limit on that side (each up to 16384) | 256x256 |
| `--max-size N` | the document and, for an indirect one, all its components together may be at most N bytes | 268435456 |
| `--timeout S` | the decoding deadline in seconds (1 to 86400) | 30 |

Values are decimal digits only. A bad command line is result 87, with a message on stderr.

An indirect document (an index whose pages are separate files) is read only from a path: its components are files
below the index's folder, after resolving symbolic links; a component outside it is result 13. From stdin it is 50.

## Output

stdout is a sequence of records:

```
tag      4 bytes, ASCII
size     4 bytes, unsigned, little endian: the payload's byte count
payload  size bytes
```

| tag | payload |
|---|---|
| `DJVW` | the protocol version, 4 bytes little endian. Always the first record |
| `ATTR` | an attribute: key, a NUL byte, value (UTF-8, no NUL). In the order below; absent ones are not written |
| `TEXT` | the text layer: valid UTF-8, the pages in order, each ended by `\n`, cut at a character boundary to `--text` bytes. Control characters other than tab and line ends, and bytes that are no UTF-8, are dropped. Not written when the document has no text |
| `PAGE` | a rendered page: index (0-based), width, height (each 4 bytes little endian), then width x height x 3 bytes of RGB, rows from the top, no padding. The page's rotation is applied |
| `DONE` | the result, 4 bytes little endian. Always the last record |

The output records (`ATTR`, `TEXT`, `PAGE`) are written only when the result is 0: a document that fails anywhere
gives `DJVW` and `DONE` only. A host must treat output without a `DONE` record (the process crashed or was killed) as
a failure, and ignore record tags it does not know (later versions may add some).

Attributes: `Format` (`DjVu`), `DocumentType` (`SinglePage`, `Bundled`, `Indirect`, `OldBundled`, `OldIndexed`),
`Pages`, `Components`, `Width`, `Height`, `Dpi`, `DjVuVersion` (of the first page), then the metadata of the
document's shared annotations and of the first page (the shared value wins): `Title`, `Author`, `Subject`,
`Keywords`, `Creator`, `Producer`, `CreationDate`, `ModDate`, each cleaned as the text and at most 64 KB.

## Result

The exit code and the `DONE` record carry the same value (the numbers of the Windows error codes of the same name):

| value | name | meaning |
|---|---|---|
| 0 | SUCCESS | |
| 2 | FILE_NOT_FOUND | the file, or a component of an indirect document, does not exist |
| 8 | NOT_ENOUGH_MEMORY | |
| 11 | BAD_FORMAT | not a DjVu document: it does not start with `AT&TFORM`, or `FORM` and a DjVu form type |
| 13 | INVALID_DATA | a DjVu document that does not decode: damaged, truncated, a component outside its folder |
| 50 | NOT_SUPPORTED | an indirect document from stdin |
| 87 | INVALID_PARAMETER | bad command line |
| 110 | OPEN_FAILED | the file exists and cannot be read |
| 157 | DISCARDED | over a limit: `--max-size`, more than 100000 pages, a page over 400 megapixels, a rendered page over 64 megapixels, the deadline |

Any other exit code (a crash) comes without a `DONE` record.

## Versions

A change that an existing host would misread raises the protocol version. New record tags, new attributes and new
options do not.
