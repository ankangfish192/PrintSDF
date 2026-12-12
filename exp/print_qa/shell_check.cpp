#include "printsdf/analysis.h"
#include "printsdf/scene.h"
#include "printsdf/ops.h"
#include "printsdf/primitives.h"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <memory>
#include <string>

using namespace printsdf;

int main(int argc, char** argv) {
    if (argc != 3) return 2;
    const double ro = std::stod(argv[1]), ri = std::stod(argv[2]);
    if (ro != 0.60 || ri != 0.57) return 2;
    const auto sphere = std::make_shared<Subtraction>(std::make_shared<Sphere>(float(ro)),
                                                     std::make_shared<Sphere>(float(ri)));
    SceneParams params;
    params.preset = 5;
    const auto cut = build_scene(params);
    if (!(cut->eval({0,-0.575f,0}) < 0 && cut->eval({0,0.575f,0}) > 0)) return 3;

    std::ofstream samples("samples.csv"), summary("summary.csv");
    samples << std::setprecision(12)
            << "model,side,index,x,y,z,expected,normal_resolved,normal_exit,abs_error,relative_error,"
               "surface_residual,tested,resolved,coverage,status\n";
    summary << std::setprecision(12)
            << "model,side,expected,points,normal_resolved,unknown,normal_coverage,mae,max_abs_error,"
               "max_rel_error,dirs_resolved,dirs_tested,dir_coverage,status_ok,max_abs_surface_residual\n";
    bool ok = true;
    auto check = [&](const SdfNode& shape, const char* model, bool half, bool inside, bool control) {
        AnalysisOptions opt;
        if (control) opt.max_thickness = 0.021f;
        constexpr int count = 512;
        const double expected = half ? 0.05 : 0.03;
        const double radius = inside ? (half ? 0.55 : ri) : ro;
        const char* side = inside ? "inner" : "outer";
        int known = 0, dirs = 0, rays = 0, good = 0;
        double errsum = 0, worst = 0, residual = 0;
        for (int i = 0; i < count; ++i) {
            // Area-stratified Fibonacci sampling. Stay clear of the flat cut at y=0.
            const double u = (i+0.5)/count, t = i*2.399963229728653;
            const double h = half ? -(0.10+0.90*u) : (2*u-1);
            const double w = radius*std::sqrt(1-h*h);
            Vec3 p(float(w*std::cos(t)), float(radius*h), float(w*std::sin(t)));
            if (!(std::abs(shape.eval(p)) < 1.e-6)) { ok=false; }
            const auto a = analyse_surface(shape,p,opt);
            const auto& b = a.thickness;
            samples << model << ',' << side << ',' << i << ',' << p.x << ',' << p.y << ',' << p.z
                    << ',' << expected << ',' << b.normal_resolved << ',';
            if (b.normal_resolved) {
                const double e = std::abs(b.normal_exit-expected);
                if (!std::isfinite(e)) ok=false;
                samples << b.normal_exit << ',' << e << ',' << e/expected;
                ++known;
                errsum += e;
                worst = std::max(e,worst);
            } else samples << ",,";
            residual = std::max(residual,std::abs(double(a.distance)));
            dirs += b.resolved;
            rays += b.tested;
            good += b.status == ProbeStatus::kOk;
            samples << ',' << a.distance << ',' << b.tested << ',' << b.resolved << ',' << b.coverage
                    << ',' << probe_status_name(b.status) << '\n';
        }
        summary << model << ',' << side << ',' << expected << ',' << count << ',' << known
                << ',' << (count-known) << ',' << double(known)/count << ',';
        if (known) summary << errsum/known << ',' << worst << ',' << worst/expected;
        else summary << ",,";
        summary << ',' << dirs << ',' << rays << ',' << double(dirs)/rays << ',' << good << ',' << residual << '\n';
        if (control ? (known != 0) : (known != count || worst > 1.e-5)) ok=false;
    };
    for(bool inner: {false,true}) {
        check(*sphere,"s05_json",false,inner,false);
        check(*cut,"cli5",true,inner,false);
    }
    check(*sphere,"short_range_control",false,false,true);
    samples.close();
    summary.close();
    return ok && samples && summary ? 0 : 1;
}
