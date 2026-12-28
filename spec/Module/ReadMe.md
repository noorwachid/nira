skip me

there is no limit on the depth of the module 
but my recomendation is:
- 1 level for simple library `Math.Vector4`
- 2 level for vendor/component for more complex library `GameEngine.Graphics.VertexBuffer`

use package.nira to prefix the library module instead of using folder to make your project flat

`source/Vector4.nira`

```nira
import Nira.Packaging

addLibrary("Math", (
    module = "Math",
    path = ["source"],
    sources = [
        "source/**.nira",
    ],
))
```
