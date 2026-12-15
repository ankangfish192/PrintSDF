// Public SDF interface. FROZEN at the end of W1 -- talk to the group before changing it.
//
// Contract (see docs/interface.md for the long version):
//   eval(p)      signed distance, negative inside, conservative (never over-estimates)
//   grad(p)      outward gradient (analytic where available)
//   lipschitz()  K >= 1 with |f(p)-f(q)| <= K |p-q|; safe step is eval(p)/K
//   aabb()       conservative box containing the surface
//   write_json() stable schema used by presets and the UI
#pragma once

#include <memory>
#include <ostream>

#include "printsdf/vec3.h"

namespace printsdf {

// Per-point attributes recorded alongside the distance. This is deliberately cheap: it does
// not carry the gradient, so one sample costs the same as one eval.
struct SdfSample {
  float distance = 0.0f;  // identical to eval(p)
  int material = -1;      // nearest tagged object, -1 when untagged or tied
  int source = -1;        // tagged subtree that produced the distance, -1 when untagged
};

class SdfNode {
 public:
  virtual ~SdfNode() = default;

  virtual float eval(const Vec3& p) const = 0;
  virtual float lipschitz() const = 0;
  virtual Aabb aabb() const = 0;
  virtual void write_json(std::ostream& os) const = 0;

  // Default: central differences. Primitives with analytic gradients override this.
  virtual Vec3 grad(const Vec3& p) const;

  // Distance plus ownership attributes. The default forwards to eval() and leaves both ids
  // unset; operators override this to propagate the winning child's ids.
  virtual SdfSample sample(const Vec3& p) const;

  // Unit outward normal. Zero-length result means the gradient degenerated (medial axis).
  Vec3 normal(const Vec3& p) const { return normalize(grad(p)); }

  // Largest step that is guaranteed not to cross the surface from p.
  float eval_scaled(const Vec3& p) const { return eval(p) / lipschitz(); }
};

using NodePtr = std::shared_ptr<const SdfNode>;

}  // namespace printsdf
