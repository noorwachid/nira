# NiraBridge
convert Nira runtime into safe managed native C++ runtime (RAII, op overload, etc)

```cpp
using nr = Nira;
using nrb = NiraBridge;

nrb::List<nr::Int> numbers = { 1, 5, 2, 7 };

nrb::List<nr::int> sorted = numbers->sorted();

nr::print(sorted.get()); // [1, 2, 5, 7]
```
