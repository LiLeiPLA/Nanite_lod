#pragma once

#ifdef UE5NANITECORE_EXPORTS
#define UE5_NANITE_API __declspec(dllexport)

#else
#define UE5_NANITE_API __declspec(dllimport)
#endif