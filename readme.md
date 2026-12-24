# Nira Programming Language

## TODO
- [ ] install virtualbox to add support on windows 10 and macos 12 monterey

- [ ] add native dynamic loading library support
  you have to specify the type to dynamic-library in the package.wk for the producer
  you implement the agreed interface to be used by the producer and consuber

  in the consumer code you can call it on the fly
  ```
  interface SQLDriver {
    func query(stmt String) SQLResult!
  }
  if DynamicLibrary.contains("DbMine.Driver.MySQL") {
      var driver = DynamicLibrary<SQLDriver>("DbMine.Driver.MySQL") or {
        print("failed to load DbMine.Driver.MySQL SQLDriver")
        return
      }
      var result = driver.query("select * from user limit 100") or {
        print("query error")
        return
      }
      for row in result.rows {
        for cell in row {
            print("\{cell}, ")
        }
        print("\n")
      }
  }
  ```
