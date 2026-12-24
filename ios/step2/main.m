/* A one-screen app that runs step 2 (Skyrim's whole program, converted) and shows the report.
 * SkyrimSE.exe is read from the app bundle (a private build only). The converted program is
 * in Frameworks/SkyrimCode.framework. The app is not linked against it: vmcheck.c reports the
 * memory layout first, then the framework is loaded with dlopen and the layout reported again,
 * so the report shows the memory map even when dyld cannot load the 2.3 GB framework. */
#import <UIKit/UIKit.h>
#include <dlfcn.h>

const char *VmCheck_Report(const char *when); /* vmcheck.c: the address space and the layout's ranges */

/* From SkyrimCode, found with dlsym once it is loaded. */
typedef const char *(*Step2RunFn)(const char *exe_path, const char *cases_path);
static volatile unsigned *step2Done, *step2Total;

@interface ProbeVC : UIViewController
@property(nonatomic, strong) UITextView *text;
@property(nonatomic, copy) NSString *report;
@property(nonatomic, copy) NSString *vm;
@end

@implementation ProbeVC
- (void)viewDidLoad {
    [super viewDidLoad];
    self.view.backgroundColor = UIColor.blackColor;
    UIButton *copy = [UIButton buttonWithType:UIButtonTypeSystem];
    [copy setTitle:@"Copy report" forState:UIControlStateNormal];
    copy.titleLabel.font = [UIFont boldSystemFontOfSize:20];
    [copy addTarget:self action:@selector(copyReport) forControlEvents:UIControlEventTouchUpInside];
    UIButton *share = [UIButton buttonWithType:UIButtonTypeSystem];
    [share setTitle:@"Share" forState:UIControlStateNormal];
    share.titleLabel.font = [UIFont boldSystemFontOfSize:20];
    [share addTarget:self action:@selector(shareReport:) forControlEvents:UIControlEventTouchUpInside];
    self.text = [UITextView new];
    self.text.editable = NO;
    self.text.backgroundColor = UIColor.blackColor;
    self.text.textColor = UIColor.whiteColor;
    self.text.font = [UIFont monospacedSystemFontOfSize:11 weight:UIFontWeightRegular];
    self.text.text = @"Running Skyrim's code...";
    UIStackView *bar = [[UIStackView alloc] initWithArrangedSubviews:@[copy, share]];
    bar.distribution = UIStackViewDistributionFillEqually;
    for (UIView *v in @[bar, self.text]) {
        v.translatesAutoresizingMaskIntoConstraints = NO;
        [self.view addSubview:v];
    }
    UILayoutGuide *g = self.view.safeAreaLayoutGuide;
    [NSLayoutConstraint activateConstraints:@[
        [bar.topAnchor constraintEqualToAnchor:g.topAnchor],
        [bar.leadingAnchor constraintEqualToAnchor:g.leadingAnchor],
        [bar.trailingAnchor constraintEqualToAnchor:g.trailingAnchor],
        [bar.heightAnchor constraintEqualToConstant:48],
        [self.text.topAnchor constraintEqualToAnchor:bar.bottomAnchor],
        [self.text.leadingAnchor constraintEqualToAnchor:g.leadingAnchor constant:6],
        [self.text.trailingAnchor constraintEqualToAnchor:g.trailingAnchor constant:-6],
        [self.text.bottomAnchor constraintEqualToAnchor:g.bottomAnchor],
    ]];
    [NSTimer scheduledTimerWithTimeInterval:0.5 repeats:YES block:^(NSTimer *t) {
        if (self.report) { [t invalidate]; return; }
        volatile unsigned *done = step2Done, *total = step2Total;
        if (done && total && *total) self.text.text = [NSString stringWithFormat:@"%@Running Skyrim's code...\n\n%u of %u tests done", self.vm ?: @"", *done, *total];
    }];
    UIApplication.sharedApplication.idleTimerDisabled = YES;
    /* First, before SkyrimCode is loaded and before Step 2 maps its fixed ranges. */
    self.vm = [NSString stringWithUTF8String:VmCheck_Report("at start, SkyrimCode not loaded yet")] ?: @"(memory report not UTF-8)\n";
    NSString *before = self.vm;
    self.text.text = [before stringByAppendingString:@"Loading SkyrimCode..."];
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        NSString *exe = [NSBundle.mainBundle pathForResource:@"SkyrimSE" ofType:@"exe"] ?: @"SkyrimSE.exe";
        NSString *cases = [NSBundle.mainBundle pathForResource:@"step2_cases" ofType:@"bin"] ?: @"step2_cases.bin";
        NSString *fw = [NSBundle.mainBundle.privateFrameworksPath stringByAppendingPathComponent:@"SkyrimCode.framework/SkyrimCode"];
        NSDate *t0 = [NSDate date];
        void *h = dlopen(fw.fileSystemRepresentation, RTLD_NOW);
        double secs = -[t0 timeIntervalSinceNow];
        NSString *r;
        if (!h) {
            const char *e = dlerror();
            r = [NSString stringWithFormat:@"%@== SkyrimCode did NOT load (%.1f s):\n%@\n", before,
                 secs, (e ? [NSString stringWithUTF8String:e] : nil) ?: @"(no dlerror text)"];
        } else {
            Step2RunFn run = (Step2RunFn)dlsym(h, "Step2_Run");
            step2Done = (volatile unsigned *)dlsym(h, "Step2_Done");
            step2Total = (volatile unsigned *)dlsym(h, "Step2_Total");
            NSString *after = [NSString stringWithUTF8String:VmCheck_Report("after SkyrimCode loaded")] ?: @"(memory report not UTF-8)\n";
            NSString *head = [NSString stringWithFormat:@"%@== SkyrimCode loaded in %.1f s\n%@", before, secs, after];
            dispatch_async(dispatch_get_main_queue(), ^{ self.vm = head; self.text.text = [head stringByAppendingString:@"Running Skyrim's code..."]; });
            if (!run || !step2Done || !step2Total) {
                r = [head stringByAppendingString:@"Step2_Run, Step2_Done or Step2_Total not found in SkyrimCode\n"];
            } else {
                const char *out = run(exe.fileSystemRepresentation, cases.fileSystemRepresentation);
                r = [head stringByAppendingString:(out ? [NSString stringWithUTF8String:out] : nil) ?: @"(report not UTF-8)\n"];
            }
        }
        NSString *docs = NSSearchPathForDirectoriesInDomains(NSDocumentDirectory, NSUserDomainMask, YES).firstObject;
        [r writeToFile:[docs stringByAppendingPathComponent:@"step2.txt"] atomically:YES
              encoding:NSUTF8StringEncoding error:nil];
        dispatch_async(dispatch_get_main_queue(), ^{ self.report = r; self.text.text = r; });
    });
}
- (void)copyReport { if (self.report) UIPasteboard.generalPasteboard.string = self.report; }
- (void)shareReport:(UIView *)sender {
    if (!self.report) return;
    UIActivityViewController *a = [[UIActivityViewController alloc] initWithActivityItems:@[self.report]
                                                                    applicationActivities:nil];
    a.popoverPresentationController.sourceView = sender;
    [self presentViewController:a animated:YES completion:nil];
}
@end

@interface ProbeApp : UIResponder <UIApplicationDelegate>
@property(nonatomic, strong) UIWindow *window;
@end
@implementation ProbeApp
- (BOOL)application:(UIApplication *)app didFinishLaunchingWithOptions:(NSDictionary *)opts {
    self.window = [[UIWindow alloc] initWithFrame:UIScreen.mainScreen.bounds];
    self.window.rootViewController = [ProbeVC new];
    [self.window makeKeyAndVisible];
    return YES;
}
@end

int main(int argc, char *argv[]) {
    @autoreleasepool { return UIApplicationMain(argc, argv, nil, NSStringFromClass(ProbeApp.class)); }
}
