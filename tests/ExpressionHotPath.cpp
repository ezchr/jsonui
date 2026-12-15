#include <jsonui/detail/UiExpr.hpp>
#include <chrono>
#include <iostream>
using namespace jsonui::engine;
using jsonui::json::Value;
int main() {
    ExprEnv env;
    env.binding=[](const std::string& n,Value& v){if(n!="#a") return false; v=Value(3);return true;};
    Value v;
    const std::string expr="((#a + 2) * (#a + 7))";
    if (!EvalExpression(expr,env,v) || v.NumberOr()!=50) return 1;
    std::string deep="#a";
    for(int i=0;i<24;++i) deep="(#a + "+deep+")";
    if(!EvalExpression(deep,env,v) || v.NumberOr()!=75) return 2;
    if(EvalExpression("(3 + )",env,v) || EvalExpression("(#missing + 1)",env,v)) return 3;
    env.variable=[&](const std::string& n,Value& out){return n=="$nested" && EvalExpression(expr,env,out);};
    if(!EvalExpression("($nested + 1)",env,v) || v.NumberOr()!=51) return 4;
    constexpr int count=500000;
    auto start=std::chrono::steady_clock::now();
    double sum=0;
    for(int i=0;i<count;++i){if(!EvalExpression(expr,env,v))return 5;sum+=v.NumberOr();}
    if(sum!=50.0*count) return 6;
    std::cout<<"Expression regression passed; "<<count<<" evaluations: "
             <<std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count()<<" ms\n";
}
