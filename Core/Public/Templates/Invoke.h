#pragma once

#include "Core/Public/Misc/Defines.h"
#include "Core/Public/Templates/RemoveReference.h"

template <typename T>
constexpr T&& Forward(typename TRemoveReference<T>::Type& Obj) noexcept
{
	return static_cast<T&&>(Obj);
}

template <typename T>
constexpr T&& Forward(typename TRemoveReference<T>::Type&& Obj) noexcept
{
	return static_cast<T&&>(Obj);
}

template <typename FuncType, typename ...ArgsType>
constexpr FORCEINLINE auto Invoke(FuncType&& Func, ArgsType&&... Args)
-> decltype(Forward<FuncType>(Func)(Forward<ArgsType>(Args)...))
{
	return Forward<FuncType>(Func)(Forward<ArgsType>(Args)...);
}

template <typename FuncType, typename ObjectType, typename... ArgsType>
constexpr FORCEINLINE auto Invoke(FuncType&& Func, ObjectType&& Object, ArgsType&&... Args)
-> decltype((Forward<ObjectType>(Object).*Forward<FuncType>(Func))(Forward<ArgsType>(Args)...))
{
	return (Forward<ObjectType>(Object).*Forward<FuncType>(Func))(Forward<ArgsType>(Args)...);
}
