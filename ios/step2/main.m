/* A one-screen app that runs step 2 (Skyrim's whole program, converted) and shows the report.
 * SkyrimSE.exe is read from the app bundle (a private build only). */
#import <UIKit/UIKit.h>

const char *Step2_Run(const char *exe_path, const char *cases_path);
extern volatile unsigned Step2_Done, Step2_Total;

@interface ProbeVC : UIViewController
@property(nonatomic, strong) UITextView *text;
@property(nonatomic, copy) NSString *report;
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
        if (Step2_Total) self.text.text = [NSString stringWithFormat:@"Running Skyrim's code...\n\n%u of %u tests done", Step2_Done, Step2_Total];
    }];
    UIApplication.sharedApplication.idleTimerDisabled = YES;
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        NSString *exe = [NSBundle.mainBundle pathForResource:@"SkyrimSE" ofType:@"exe"] ?: @"SkyrimSE.exe";
        NSString *cases = [NSBundle.mainBundle pathForResource:@"step2_cases" ofType:@"bin"] ?: @"step2_cases.bin";
        NSString *r = [NSString stringWithUTF8String:Step2_Run(exe.fileSystemRepresentation, cases.fileSystemRepresentation)];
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
