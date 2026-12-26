/* LOCAL ADDITION: shared by the two parts of libhao_metal.dylib (metal.m, metal_copies.m). */
#pragma once
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>

/* The method of the object's own class is replaced by what `make` gives, once for a class and a part ("who"); make gets the method
 * that was there. */
void hao_metal_hook(const char *who, id object, SEL sel, id (^make)(IMP was));
void hao_metal_copies(id<MTLDevice> device);
