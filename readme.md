# Nira Programming Language

add signal utility on io package to handle kernel signal.

refactor the AsyncIO to only have .read and .write other api like .open .close should be on library level.

refactor all of io, disk, network, to remove the Text suffix all of data transfer will use `[Byte]` instead to simplify the api.

and the string can be created from `[Byte]` with `String.fromBytes([Byte])` and vice versa `String.toBytes()`
`String.fromBytes` could fail if its not valid utf-8

i want io stdin, stdout, stderr have this api
```
# read stdin
var chunk = await IO.read(1024)!

# notify on stdin input
IO.onRead(chunk -> {
    var content = String.fromBytes(chunk) or {
        print("invalid text")
        return
    }
    print("out: \{content}")
})

# write to stdout
await IO.write(String.toBytes("hello world"))!

# write to stderr
await IO.writeError(String.toBytes("error occured"))!
```

i want process to have this api 
``` 
var proc = Process(["nira", "--help"], (
    inputStream = String.toBytes("hello world"),
    onOutputStream = chunk -> {
        var content = String.fromBytes(chunk) or {
            print("invalid text")
            return
        }
        print("out: \{content}")

        # you can get the current id with id read only property
        print("program id: \{proc.id}")

        # later point
        await proc.writeStdin(String.toBytes("hello again"))!
    },
    onErrorStream = chunk -> {
        var content = String.fromBytes(chunk) or {
            print("invalid text")
            return
        }
        print("err: \{content}")
    },
    onExit = exitCode -> {
        print("exit: \{exitCode}")
    },
))

```
add test on every feature for the runtime on their own package folder instead of on the compiler side.

you are free to change the compiler to update the latest changes and update the global nira with `sh install.sh`
