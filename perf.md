# paralel parsing
```
- A
  - B
- B
  - D
- C
  - E
```
- step 1: group all leaves
  - `E,D` they can be checked independently
- step 2 leaf level 2 and so on untill the root is covered
  - `C,B` 
  - `A`
