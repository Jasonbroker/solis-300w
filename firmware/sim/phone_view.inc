// Deterministic display scenarios only. The signed control protocol is
// exercised separately against the linked ARM code in test_phone_settings.
static bool sim_phone_paired,sim_pair_request,sim_binding_error,sim_binding_failure;
static bool phone_bound(void){return sim_phone_paired;}
static bool phone_binding_unsaved(void){return sim_binding_error;}
static bool phone_pending(unsigned *code){
    *code=123456;
    return sim_pair_request && bt_sharing();
}
static void phone_accept(void){
    if(sim_pair_request && bt_sharing())sim_phone_paired=true;
    sim_pair_request=false;
}
static void phone_revoke(void){
    sim_phone_paired=false;
    sim_binding_error=sim_binding_failure;
}
