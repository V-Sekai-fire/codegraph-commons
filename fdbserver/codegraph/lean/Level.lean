import TrustLean.MicroC.FuncEval

/-!
# A frontier level of a kernel

Eight problems, each a list of calls with the results the specification gives, and the planted defects those calls must
expose. `Vectors.lean` turns a level into C that `contrib/codegraph/frontier/kernels.py` compiles and runs.
-/

namespace CodeGraph
open TrustLean

def word (n : UInt32) : Arg32 := .val (.w n)

/-- A call, the word or `bool` (as 0 or 1) it returns, and the cells its buffers end with. -/
structure Call where
  func : MicroCFunc
  args : List Arg32
  want : UInt32
  buffers : List (List UInt32)

structure Level where
  /-- The generated files' name, without the extension. -/
  base : String
  funcs : List MicroCFunc
  problems : List (String × List Call)
  /-- Wrong versions of a function in `funcs`, by the name of the mistake. -/
  defects : List (String × MicroCFunc)

/-- The generated files with one function replaced by a wrong one. -/
def Level.withDefect (l : Level) (wrong : MicroCFunc) : List MicroCFunc :=
  l.funcs.map fun f => if f.name == wrong.name then wrong else f

end CodeGraph
