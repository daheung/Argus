#pragma once
#include "Core/Public/Templates/EnableIf.h"

//template<auto F, auto... Args>
//struct is_constexpr_invocable {
//private:
//    template<auto G, auto... A,
//        int = (static_cast<void>(G(A...)), 0)
//    >
//    static std::true_type test(int);
//
//    template<auto, auto...>
//    static std::false_type test(...);
//
//public:
//    static constexpr bool value =
//        decltype(test<F, Args...>(0))::value;
//};
//
//template<auto F, auto... Args>
//inline constexpr bool is_constexpr_invocable_v =
//is_constexpr_invocable<F, Args...>::value;
//
