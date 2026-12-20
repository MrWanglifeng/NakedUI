# JNI 使用固定类名和方法名回调视图和编辑器。
-keep class org.nakedui.NakedUIView { *; }
-keep class org.nakedui.NakedUIView$SavedState { *; }
-keepclasseswithmembernames class org.nakedui.** { native <methods>; }
