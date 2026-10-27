# NiraBridge
convert Nira runtime into safe managed native C++ runtime (RAII, op overload, etc)

```cpp
using nr = Nira;
using nrb = NiraBridge;

nrb::List<nr::m_Int> m_numbers = { 1, 5, 2, 7 };

nrb::List<nr::m_int> m_sorted = m_numbers->m_sorted();

nr::m_print(m_sorted.get()); // [1, 2, 5, 7]
```
