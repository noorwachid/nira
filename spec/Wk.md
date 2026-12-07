# WK Specification

## Size
- `Int`: using signed 64 bit integer
- `Float`: using double precision (64-bit) floating point IEEE 754

## Grammar
- `Value`:
  - `Null`
  - `Bool` 
  - `Int` 
  - `Float` 
  - `List`
  - `HashTable` 
  - `Tuple`
- `Null`: `null`
- `Bool`:
  - `false`
  - `true`
- `Int`: `/[0-9][0-9']*/`
- `Float`: `/[0-9][0-9']*\.[0-9][0-9']*/`
- `String`: `"`, `/[^"]/`, `"`
- `List`: `[`, `Value`..., `]`
- `HashTable`: `{`, (`String`, `:`, `Value`)..., `}`
- `Tuple`: `(`, (`/[a-z_][a-z_A-Z0-9]*/`, `:`, `Value`)..., `)`
- `Compact_Array_HashTable`: `{`, `String`..., `:`, `[`, `Value`..., `]`, `}`
- `Compact_HashTable_HashTable`: `{`, `String`..., `:`, `{`, (`String`, `:`, `Value`...), `}`, `}`
- `Compact_Tuple_HashTable`: `{`, `String`..., `:`, `(`, (`/[a-z_][a-z_A-Z0-9]*/`, `:`, `Value`...), `)`, `}`
- `Compact_Array_Tuple`: `(`, `/[a-z_][a-z_A-Z0-9]*/`..., `:`, `[`, `Value`..., `]`, `)`
- `Compact_HashTable_Tuple`: `(`, `/[a-z_][a-z_A-Z0-9]*/`..., `:`, `{`, (`String`, `:`, `Value`...), `}`, `)`
- `Compact_Tuple_Tuple`: `(`, `/[a-z_][a-z_A-Z0-9]*/`..., `:`, `(`, (`/[a-z_][a-z_A-Z0-9]*/`, `:`, `Value`...), `)`, `)`

## Example

### Basic Example
```
(
	# comment
	
	# null
	weapon: null,
	
	# bool
	enabled: true,
	
	# int
	score: 1'000'000,
	
	# float
	scale: 0.5,
	
	# string
	status: "Pending",
	escape: "the usual suspect \t\r\n\"\\ the rest using 2 digit hexcode \x25",
	
	# list
	authors: ["Smith", "Witherspoon"],
	colors: [
		"Red",
		"Yellow",
		"Green",
	],
	
	# hash-table
	vaccines: { "PCV": 1, "DPT": 3, "JPR-C": 1 },
	abbreviation: {
		"e.g.": "for example",
		"i.e.": "that is",
	},
	
	# tuple
	person: (
		name: "Zack",
		age: 24,
		favouriteColor: "Aquamarine",
	),
)
```

### Compact Example
```
(
	# compact array of hashtable
	usages1: {
		"Medicine Name", "Dosage", "Frequency", "Purpose", "Status": [
			"Lisinopril", "10 mg", "Once daily", "Blood pressure", "Current",
			"Amoxicillin", "500 mg", "Every 8 hours", "Bacterial infection", "Completed",
			"Vitamin D3", "1000 IU", "Once daily", "Supplement", "Current",
		]
	},

	# compact hashtable of hashtable
	usages2: {
		"Dosage", "Frequency", "Purpose", "Status": {
			"Lisinopril": "10 mg", "Once daily", "Blood pressure", "Current",
			"Amoxicillin": "500 mg", "Every 8 hours", "Bacterial infection", "Completed",
			"Vitamin D3": "1000 IU", "Once daily", "Supplement", "Current",
		}
	},

	# compact tuple of hashtable
	usages3: {
		"dosage", "Frequency", "Purpose", "Status": (
			lisinopril: "10 mg", "Once daily", "Blood pressure", "Current",
			amoxicillin: "500 mg", "Every 8 hours", "Bacterial infection", "Completed",
			vitaminD3: "1000 IU", "Once daily", "Supplement", "Current",
		)
	},

	# compact array of tuple
	users1: (
		name, age, favouriteColor: [
			"Zack", 24, "Aquamarine",
			"Bruno", 22, "Red",
			"Sri", 26, "Yellow",
		]
	),

	# compact hashtable of tuple
	users2: (
		age, favouriteColor: {
			"Zack": 24, "Aquamarine",
			"Bruno": 22, "Red",
			"Sri": 26, "Yellow",
		}
	),

	# compact tuple of tuple
	users3: (
		age, favouriteColor: (
			zack: 24, "Aquamarine",
			bruno: 22, "Red",
			sri: 26, "Yellow",
		)
	),
)
```

