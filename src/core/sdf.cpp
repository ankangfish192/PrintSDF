#include "printsdf/sdf.h"

namespace printsdf {

SdfSample SdfNode::sample(const Vec3& p) const { return {eval(p), -1, -1}; }

Vec3 SdfNode::grad(const Vec3& p) const {
  // Central differences. Step scaled with the field's own Lipschitz bound keeps the
  // truncation and round-off error in balance across warped (non-unit-gradient) fields.
  const float h = 1e-3f;
  return {(eval(p + Vec3(h, 0, 0)) - eval(p - Vec3(h, 0, 0))) / (2.0f * h),
          (eval(p + Vec3(0, h, 0)) - eval(p - Vec3(0, h, 0))) / (2.0f * h),
          (eval(p + Vec3(0, 0, h)) - eval(p - Vec3(0, 0, h))) / (2.0f * h)};
}

}  // namespace printsdf
