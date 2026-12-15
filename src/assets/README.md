# Assets

Assets are split by semantic role.

## resources/

Reusable building blocks that other assets can reference:

- animation
- font
- image
- midi
- model
- sequence
- sprite
- texture

## content/

Game-authored concepts composed from or referring to resources:

- animation presentation
- floor
- identity kit
- interface
- item
- location
- map
- message
- message animation
- NPC
- parameter
- spot animation
- varbit
- varp

`content/definition/` contains only the shared definition-table format
infrastructure. Individual game domains do not live under a generic
`definition/` umbrella.

## Native location records

`LocationDecoder` reads one opcode record into `LocationData`.
`LocationEncoder` emits the native representation of that data, omitting fields
with their default values. The record's position in `loc.dat` and `loc.idx`
supplies its definition ID. Model lists use either typed or untyped references
throughout, actions occupy five fixed slots, and text ends with byte 10.
Scale and translation fields use native integer units. Optional IDs reserve
`0xffff` for absence.

Morph tables store one to 256 indexed IDs and a separate optional fallback ID.
The encoder uses opcode 92 when a fallback ID is present and opcode 77 otherwise.
The encoder validates that a record fits the native field widths. Model and
morph ID resolution belongs to the code managing the corresponding asset tables.
