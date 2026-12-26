#import <Cocoa/Cocoa.h>
#include <sys/sysctl.h>
int main(int argc, char **argv) { @autoreleasepool {
  NSApplication *app = [NSApplication sharedApplication];
  [app setActivationPolicy:NSApplicationActivationPolicyRegular];
  NSWindow *w = [[NSWindow alloc] initWithContentRect:NSMakeRect(200,300,420,160) styleMask:NSWindowStyleMaskTitled|NSWindowStyleMaskClosable backing:NSBackingStoreBuffered defer:NO];
  w.title = @"HelloArm";
#if defined(__arm64__)
  NSString *arch = @"arm64 code";
#else
  NSString *arch = @"x86_64 code";
#endif
  NSTextField *l = [NSTextField labelWithString:[NSString stringWithFormat:@"Hello from %@ on an Intel Mac", arch]];
  l.frame = NSMakeRect(30,60,360,30); [w.contentView addSubview:l];
  [w makeKeyAndOrderFront:nil]; [app activateIgnoringOtherApps:YES];
  [[NSString stringWithFormat:@"started %@\n", arch] writeToFile:@"/tmp/helloarm.out" atomically:YES encoding:NSUTF8StringEncoding error:nil];
  if (argc > 1) { dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 4*NSEC_PER_SEC), dispatch_get_main_queue(), ^{ [app terminate:nil]; }); }
  [app run]; } return 0; }
