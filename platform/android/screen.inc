#include <android/native_window_jni.h>
#include <pthread.h>
static pthread_mutex_t surface_mutex=PTHREAD_MUTEX_INITIALIZER;
static ANativeWindow *presentation;
static SDL_Surface *frame_b;
JNIEXPORT void JNICALL Java_br_com_decks4all_alpha_Player_deckSurface(JNIEnv *env,jclass cls,jobject surface) {
    (void)cls;
    pthread_mutex_lock(&surface_mutex);
    if (presentation) ANativeWindow_release(presentation);
    presentation=surface?ANativeWindow_fromSurface(env,surface):NULL;
    pthread_mutex_unlock(&surface_mutex);
}
JNIEXPORT void JNICALL Java_br_com_decks4all_alpha_Player_deckTap(JNIEnv *env,jclass cls,jfloat x,jfloat y,jboolean down) {
    (void)env; (void)cls;
    SDL_Event e={0}; e.type=down?SDL_MOUSEBUTTONDOWN:SDL_MOUSEBUTTONUP;
    e.button.button=SDL_BUTTON_LEFT; e.button.windowID=0xf0de;
    e.button.x=x*SCREEN_W; e.button.y=y*SCREEN_H; SDL_PushEvent(&e);
}
/* CARDBOARD_V1 */
JNIEXPORT void JNICALL Java_br_com_decks4all_alpha_Player_headPose(JNIEnv *env,jclass cls,jfloat x,jfloat y,jfloat z,jfloat w) {
    (void)env; (void)cls; mono_vr_pose(x,y,z,w);
}
JNIEXPORT void JNICALL Java_br_com_decks4all_alpha_Player_screenPpm(JNIEnv *env,jclass cls,jfloat ppm) {
    (void)env; (void)cls; mono_vr_ppm(ppm);
}
static int presentation_show(int on) {
    JNIEnv *env=SDL_AndroidGetJNIEnv();
    jobject activity=SDL_AndroidGetActivity();
    if (!activity) return 0;
    jclass cls=(*env)->GetObjectClass(env,activity);
    jmethodID show=(*env)->GetMethodID(env,cls,"secondScreen","(Z)Z");
    int ok=(*env)->CallBooleanMethod(env,activity,show,(jboolean)on);
    (*env)->DeleteLocalRef(env,cls); (*env)->DeleteLocalRef(env,activity);
    return ok;
}
static void presentation_draw(void) {
    pthread_mutex_lock(&surface_mutex);
    ANativeWindow *w=presentation;
    if (w) ANativeWindow_acquire(w);
    pthread_mutex_unlock(&surface_mutex);
    if (!w) return;
    if (ANativeWindow_getWidth(w)!=frame_b->w || ANativeWindow_getHeight(w)!=frame_b->h ||
        ANativeWindow_getFormat(w)!=WINDOW_FORMAT_RGBA_8888)
        ANativeWindow_setBuffersGeometry(w,frame_b->w,frame_b->h,WINDOW_FORMAT_RGBA_8888);
    ANativeWindow_Buffer buf;
    if (!ANativeWindow_lock(w,&buf,NULL)) {
        if (buf.format==WINDOW_FORMAT_RGBA_8888 && buf.width==frame_b->w && buf.height==frame_b->h)
            for (int y=0;y<buf.height;y++)
                memcpy((char *)buf.bits+4*y*buf.stride,(char *)frame_b->pixels+y*frame_b->pitch,4*buf.width);
        ANativeWindow_unlockAndPost(w);
    }
    ANativeWindow_release(w);
}
