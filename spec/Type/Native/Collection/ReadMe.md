# String
String is value type with copy on write optimization
- String literal will be compiled as constant string.
  They dont require memory allocation since they point to the readonly data section.
- Small string that usually common for string builder also do not allocate heap memory.
  15 bytes string payload are embeded in the struct directly.
- Only dynamic large string require memory allocation.
- Any modification on the string will trigger copy if there is more than one reference for heap string and constant string,
  since inline string already have copy of their own data.

```
memory layout (two pointer)
| BBBB'BBBB | BBBB'BBBB |

mode 1 (inline string)
  - first-two bit set to 00
  - next 6 bit is the size
  - next 15 byte is the inline payload
| MM'ZZZZZZ | BBB'BBBB'BBBB'BBBB |

mode 2 (constant string)
  - first-two bit set to 01
  - next 6 bit set to zero
  - next 7 byte is the size
  - next 8 byte is the pointer to readonly data section
| MM'000000 BBB'BBBB | BBBB'BBBB |

mode 3 (heap string)
  - first-two bit set to 10
  - next 6 bit set to zero
  - next 7 byte is set to zero
  - next 8 byte is the pointer to heap data
| MM'000000 BBB'BBBB | BBBB'BBBB |

  - heap structure
    - ref count
    - count
    - capacity
    - items (allocated once with the heap structure)
```

# Array

# HashTable
