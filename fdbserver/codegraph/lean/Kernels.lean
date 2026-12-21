import WriterClaim

/-! Every kernel level. `Export.lean`, `Vectors.lean` and `Axioms.lean` read this list. -/

namespace CodeGraph

def levels : List Level := [WriterClaim.level]

end CodeGraph
