import Lake
open Lake DSL

-- The CodeGraph role's integer kernels: specified and proved in Lean, printed as C by Trust-Lean's proved printer.
package «codegraph-kernels» where

require TrustLean from git
  "https://github.com/V-Sekai-fire/trust-lean.git" @ "39a6c2672d2b32ad3acce34b3126ab6593d3cc93"

@[default_target]
lean_lib «CodeGraphKernels» where
  roots := #[`Level, `WriterClaim, `Scale, `Place, `Kernels]
