# Nira Programming Language

## TODO
- [ ] install virtualbox to add support on windows 10 and macos 12 monterey

```
class A {
    var field Int
    var prop Int {
        get { return field }
        set { field = value }
    }
    create() {
        field = 0
    }

    func callback() {
    }

    func definer() {
        var x = () -> {
            field = 1
            prop = prop + 1
            callback()
        }
    }
}
```
