#pragma once

// The takes and the gives of the large blocks of five programs of PyTorch, for
// bench_alloc_cells_programs.cpp.
//
// Origin
//   PyTorch 2.15 ran each program on its device meta, so each tensor had its real
//   size and its real life, and no op computed.  Only the blocks of more than 2 MiB
//   stand here, in the order of the program.  The sizes of the inputs are draws of a
//   fixed seed.
//     program_resnet_same_size    ResNet-50, training with 32 images of 224 x 224, 6 iterations
//     program_resnet_new_sizes    the same with images of 160 to 256, 10 iterations
//     program_gpt2_same_length    GPT-2, training with 8 texts of 256 tokens, 5 iterations
//     program_gpt2_new_lengths    the same with texts of 76 to 433 tokens, 10 iterations
//     program_bert_new_lengths    BERT base, inference with 32 texts of 31 to 461 tokens, 20 iterations
//   Each pair of a same and a new size shows the cost of the sizes that change.
//
// Text of the steps
//   A row of steps is the work of one iteration.  A capital letter takes a block, and it
//   names the size of the block: A is the first size of the turn.  Small letters give a
//   block back.  They are the count of the takes since the take of that block, that
//   take included, as a number in base 26 with the lowest digit first.  A comma stands
//   before each digit but the last one.  So "ABcb" takes a block of the size A
//   and one of the size B, gives back the first of them, which is two takes old, and
//   then the second one.
//
// Turns
//   A turn is one iteration: a row of steps and the place of its first size.  Two
//   iterations with the same steps share the row, also in two programs.

#include <fixy/Core.h>

#include <cstddef>
#include <cstdint>

#include "bench_alloc_cells_table.h"

namespace alloc_cells {

// One iteration of a program.
struct ProgramTurn final {
    // The row of kProgramSteps, the place of the first size in kProgramSizes, and the count
    // of the takes.
    std::uint16_t steps = 0;
    std::uint16_t first_size = 0;
    std::uint16_t takes = 0;
};

inline constexpr ::fixy::FixedArray<::fixy::TextView, 8> kProgramSteps{
    ::fixy::TextView{
        "ABBCDCCCCBBBBbCCCCBBCCCCBBDDEEDDDDbEEEEDDEEEEDDEEEEDDCCFFCCCCbFFFFCCFFFFCCFFFFCCFFFFCCFFFFCCEEGGEEEE"
        "bGGGGEEGGGGEEHEEecEgGIdGkdGmcGJdGqdGscEIdEndExcEzGIdG,dbdG,fbcGJdG,jbdG,lbcEIdEndE,sbcE,sbCKdE,xbfGI"
        "dG,bcdG,dccEJdE,hcdE,jccCcCncC,nccC,pcFcF,sccF,uccFLdF,ycdF,adcCcClcC,edcC,gdFcF,jdcF,ldcFLdF,pddF,r"
        "dcCcClcC,vdcC,xdFcF,aecF,cecFLdF,gedF,iecCcClcC,mecC,oeFcF,recF,tecFLdF,xedF,zecCcClcC,dfcC,ffFcF,if"
        "cF,kfcFLdF,ofdF,qfcCcClcC,wfcC,wfDcC,ageFcF,dgcF,fgcCLdC,jgdC,lgcDcDlcD,pgcD,rgEcE,ugcE,wgcEcE,zgcE,"
        "bhcDcDkcD,fhcD,hhEcE,khcE,mhcEcE,phcE,rhcDcDkcD,vhcD,xhEcE,aicE,cicEcE,ficE,hicDcDkcD,nicD,niBcD,rie"
        "EcE,uicE,wicDcD,zicD,bjcBcBkcB,fjcB,hjCcC,kjcC,mjcCcC,pjcC,rjcBcBkcB,vjcB,xjCcC,akcC,ckcCcC,fkcC,hkc"
        "BcBkcB,nkcB,nkCcB,rkeCcC,ukcC,wkcCcC,zkcC,blcC,elcCkcB,flcB,ilcB,klcbLLLLLLJIKIJIIJIH,wh,rh,nh,jh,eh"
        ",ah,wg,rg,og,kg,zf,of,df,se,he,ud,bm"},
    ::fixy::TextView{
        "ABBCDCCCCBBBBbCCCCBBCCCCBBDDEEDDDDbEEEEDDEEEEDDEEEEDDCCFFCCCCbFFFFCCFFFFCCFFFFCCFFFFCCFFFFCCEEGGEEEE"
        "bGGGGEEGGGGEEHEEecEgGIdGkdGmcGJdGqdGscEIdEndExcEzGIdG,dbdG,fbcGJdG,jbdG,lbcEIdEndE,sbcE,sbCKdE,xbfGI"
        "dG,bcdG,dccEJdE,hcdE,jccCcCncC,nccC,pcFcF,sccF,uccFLdF,ycdF,adcCcClcC,edcC,gdFcF,jdcF,ldcFLdF,pddF,r"
        "dcCcClcC,vdcC,xdFcF,aecF,cecFLdF,gedF,iecCcClcC,mecC,oeFcF,recF,tecFLdF,xedF,zecCcClcC,dfcC,ffFcF,if"
        "cF,kfcFLdF,ofdF,qfcCcClcC,wfcC,wfDcC,ageFcF,dgcF,fgcCLdC,jgdC,lgcDcDlcD,pgcD,rgEcE,ugcE,wgcEcE,zgcE,"
        "bhcDcDkcD,fhcD,hhEcE,khcE,mhcEcE,phcE,rhcDcDkcD,vhcD,xhEcE,aicE,cicEcE,ficE,hicDcDkcD,nicD,niBcD,rie"
        "EcE,uicE,wicDcD,zicD,bjcBcBkcB,fjcB,hjCcC,kjcC,mjcCcC,pjcC,rjcBcBkcB,vjcB,xjCcC,akcC,ckcCcC,fkcC,hkc"
        "BcBkcB,nkcB,nkCcB,rkeCcC,ukcC,wkcCcC,zkcC,blcC,elcCkcB,flcB,ilcB,klcb,gh,bh,xg,tg,og,kg,gg,bg,yf,uf,"
        "jf,ye,ne,ce,rd,ed,ll"},
    ::fixy::TextView{
        "ABBCDCCCCBBBBbCCCCBBCCCCBBDDEEDDDDbEEEEDDEEEEDDEEEEDDCCFFCCCCbFFFFCCFFFFCCFFFFCCFFFFCCFFFFCCEEEEEEbE"
        "EEEGEEecEgHcIEHEhdEncEpHcIEHEhdEycEyCJdE,dbfHcEIE,ibdE,kbcCcCkcC,obcC,qbFcF,tbcF,vbcFKdF,zbdF,bccCcC"
        "lcC,fccC,hcFcF,kccF,mccFKdF,qcdF,sccCcClcC,wccC,ycFcF,bdcF,ddcFKdF,hddF,jdcCcClcC,ndcC,pdFcF,sdcF,ud"
        "cFKdF,yddF,aecCcClcC,eecC,geFcF,jecF,lecFKdF,pedF,recCcClcC,xecC,xeDcC,bfeFcF,efcF,gfcCKdC,kfdC,mfcD"
        "cDlcD,qfcD,sfEcE,vfcE,xfcEcE,agcE,cgcDcDkcD,ggcD,igEcE,lgcE,ngcEcE,qgcE,sgcDcDkcD,wgcD,ygEcE,bhcE,dh"
        "cEcE,ghcE,ihcDcDkcD,ohcD,ohBcD,sheEcE,vhcE,xhcDcD,aicD,cicBcBkcB,gicB,iiCcC,licC,nicCcC,qicC,sicBcBk"
        "cB,wicB,yiCcC,bjcC,djcCcC,gjcC,ijcBcBkcB,ojcB,ojCcB,sjeCcC,vjcC,xjcCcC,akcC,ckcC,fkcCkcB,gkcB,jkcB,l"
        "kcb,rg,ng,mg,kg,gg,fg,dg,yf,wf,uf,jf,ye,ne,ce,rd,ed,mk"},
    ::fixy::TextView{
        "AAAAdABAAAAACCcCcCCAjAcAAAqdAACCCCcCcCcCcCCAAAdAqcABAAAAACCcCcCCAjAcAAAqdAACCCCcCcCcCcCCAAAdAqcABAAA"
        "AACCcCcCCAjAcAAAqdAACCCCcCcCcCcCCAAAdAqcABAAAAACCcCcCCAjAcAAAqdAACCCCcCcCcCcCCAAAdAqcABAAAAACCcCcCCA"
        "jAcAAAqdAACCCCcCcCcCcCCAAAdAqcABAAAAACCcCcCCAjAcAAAqdAACCCCcCcCcCcCCAAAdAqcABAAAAACCcCcCCAjAcAAAqdAA"
        "CCCCcCcCcCcCCAAAdAqcABAAAAACCcCcCCAjAcAAAqdAACCCCcCcCcCcCCAAAdAqcABAAAAACCcCcCCAjAcAAAqdAACCCCcCcCcC"
        "cCCAAAdAqcABAAAAACCcCcCCAjAcAAAqdAACCCCcCcCcCcCCAAAdAqcABAAAAACCcCcCCAjAcAAAqdAACCCCcCcCcCcCCAAAdAqc"
        "ABAAAAACCcCcCCAjAcAAAqdAACCCCcCcCcCcCCAAAdAqcA,zoD,uo,on,im,cl,wj,qi,kh,eg,ye,sd,mc,gbDDDdcEAhdAjcAm"
        "CFqdCCzteCvdCcCCCC,gbedcCgcCjCdcAF,mbdA,obdAtcA,sbAG,wbdAdAC,jc,bcdC,dccC,fccAA,lc,kcdAdAdAcAkBfdcAH"
        ",xcdA,zcdAucA,ddCF,hddCC,qd,kdeC,mddCcCCCC,xdedcCgcCjCdcAF,dedA,fedAtcA,jeAG,nedAdAC,af,sedC,uecC,we"
        "cAA,cf,bfdAdAdAcAkBfdcAH,ofdA,qfdAucA,ufCF,yfdCC,hg,bgeC,dgdCcCCCC,ogedcCgcCjCdcAF,ugdA,wgdAtcA,ahAG"
        ",ehdAdAC,rh,jhdC,lhcC,nhcAA,th,shdAdAdAcAkBfdcAH,fidA,hidAucA,liCF,pidCC,yi,sieC,uidCcCCCC,fjedcCgcC"
        "jCdcAF,ljdA,njdAtcA,rjAG,vjdAdAC,ik,akdC,ckcC,ekcAA,kk,jkdAdAdAcAkBfdcAH,wkdA,ykdAucA,clCF,gldCC,pl,"
        "jleC,lldCcCCCC,wledcCgcCjCdcAF,cmdA,emdAtcA,imAG,mmdAdAC,zm,rmdC,tmcC,vmcAA,bn,andAdAdAcAkBfdcAH,nnd"
        "A,pndAucA,tnCF,xndCC,go,aoeC,codCcCCCC,noedcCgcCjCdcAF,todA,vodAtcA,zoAG,dpdAdAC,qp,ipdC,kpcC,mpcAA,"
        "sp,rpdAdAdAcAkBfdcAH,eqdA,gqdAucA,kqCF,oqdCC,xq,rqeC,tqdCcCCCC,eredcCgcCjCdcAF,krdA,mrdAtcA,qrAG,urd"
        "AdAC,hs,zrdC,bscC,dscAA,js,isdAdAdAcAkBfdcAH,vsdA,xsdAucA,btCF,ftdCC,ot,iteC,ktdCcCCCC,vtedcCgcCjCdc"
        "AF,budA,dudAtcA,huAG,ludAdAC,yu,qudC,sucC,uucAA,av,zudAdAdAcAkBfdcAH,mvdA,ovdAucA,svCF,wvdCC,fw,zveC"
        ",bwdCcCCCC,mwedcCgcCjCdcAF,swdA,uwdAtcA,ywAG,cxdAdAC,px,hxdC,jxcC,lxcAA,rx,qxdAdAdAcAkBfdcAH,dydA,fy"
        "dAucA,jyCF,nydCC,wy,qyeC,sydCcCCCC,dzedcCgcCjCdcAF,jzdA,lzdAtcA,pzAG,tzdAdAC,g,ab,yzdC,a,abcC,c,abcA"
        "A,i,ab,h,abdAdAdAcAkBfdcAH,u,abdA,w,abdAucA,a,bbCF,e,bbdCC,n,bb,h,bbeC,j,bbdCcCCCC,u,bbedcCgcCjCdcAF"
        ",a,cbdA,c,cbdAtcA,g,cbAG,k,cbdAdAC,x,cb,p,cbdC,r,cbcC,t,cbcAA,z,cb,y,cbdAdAdAcAkBfdcAH,l,dbdA,n,dbdA"
        "ucA,r,dbCF,v,dbdCC,e,eb,y,dbeC,a,ebdCcCCCC,l,ebedcCgcCjCdcAF,r,ebdA,t,ebdAtcA,x,ebAG,b,fbdAdAC,o,fb,"
        "g,fbdC,i,fbcC,k,fbcAA,q,fb,p,fbdAdAdAcAkBfdcAH,c,gbdA,e,gbdAucA,h,gbcIEdE,jrcEEIIHHGGFFFFHHGGFFFFHHG"
        "GFFFFHHGGFFFFHHGGFFFFHHGGFFFFHHGGFFFFHHGGFFFFHHGGFFFFHHGGFFFFHHGGFFFFHHGGFFFFEEcIIcdbHHcbGGcbFFcbFFc"
        "bHHcbGGcbFFcbFFcbHHcbGGcbFFcbFFcbHHcbGGcbFFcbFFcbHHcbGGcbFFcbFFcbHHcbGGcbFFcbFFcbHHcbGGcbFFcbFFcbHHc"
        "bGGcbFFcbFFcbHHcbGGcbFFcbFFcbHHcbGGcbFFcbFFcbHHcbGGcbFFcbFFcbHHcbGGcbFFcbFFcb,wy,jy,ey,qx,lx,yw,tw,f"
        "w,aw,nv,iv,uu,pu,cu,xt,jt,et,rs,ms,yr,tr,gr,br,nq,iq,vp,qp,cp,xo,ko,fo,rn,mn,zm,um,gm,bm,ol,jl,vk,qk"
        ",dk,yj,kj,fj,si,ni,zh,vh,th,fz"},
    ::fixy::TextView{
        "AAAAdABAAAAACCcCcCCAjAcAAAqdAADDDDcDcDcDcDDAAAdAqcABAAAAACCcCcCCAjAcAAAqdAADDDDcDcDcDcDDAAAdAqcABAAA"
        "AACCcCcCCAjAcAAAqdAADDDDcDcDcDcDDAAAdAqcABAAAAACCcCcCCAjAcAAAqdAADDDDcDcDcDcDDAAAdAqcABAAAAACCcCcCCA"
        "jAcAAAqdAADDDDcDcDcDcDDAAAdAqcABAAAAACCcCcCCAjAcAAAqdAADDDDcDcDcDcDDAAAdAqcABAAAAACCcCcCCAjAcAAAqdAA"
        "DDDDcDcDcDcDDAAAdAqcABAAAAACCcCcCCAjAcAAAqdAADDDDcDcDcDcDDAAAdAqcABAAAAACCcCcCCAjAcAAAqdAADDDDcDcDcD"
        "cDDAAAdAqcABAAAAACCcCcCCAjAcAAAqdAADDDDcDcDcDcDDAAAdAqcABAAAAACCcCcCCAjAcAAAqdAADDDDcDcDcDcDDAAAdAqc"
        "ABAAAAACCcCcCCAjAcAAAqdAADDDDcDcDcDcDDAAAdAqcA,zoE,uo,on,im,cl,wj,qi,kh,eg,ye,sd,mc,gbEEEdcFAhdAjcAm"
        "DGqdDDzteDvdDcDDDD,gbedcDgcDjDdcAG,mbdA,obdAtcA,sbAH,wbdAdAC,jc,bcdC,dccC,fccAA,lc,kcdAdAdAcAkBfdcAI"
        ",xcdA,zcdAucA,ddDG,hddDD,qd,kdeD,mddDcDDDD,xdedcDgcDjDdcAG,dedA,fedAtcA,jeAH,nedAdAC,af,sedC,uecC,we"
        "cAA,cf,bfdAdAdAcAkBfdcAI,ofdA,qfdAucA,ufDG,yfdDD,hg,bgeD,dgdDcDDDD,ogedcDgcDjDdcAG,ugdA,wgdAtcA,ahAH"
        ",ehdAdAC,rh,jhdC,lhcC,nhcAA,th,shdAdAdAcAkBfdcAI,fidA,hidAucA,liDG,pidDD,yi,sieD,uidDcDDDD,fjedcDgcD"
        "jDdcAG,ljdA,njdAtcA,rjAH,vjdAdAC,ik,akdC,ckcC,ekcAA,kk,jkdAdAdAcAkBfdcAI,wkdA,ykdAucA,clDG,gldDD,pl,"
        "jleD,lldDcDDDD,wledcDgcDjDdcAG,cmdA,emdAtcA,imAH,mmdAdAC,zm,rmdC,tmcC,vmcAA,bn,andAdAdAcAkBfdcAI,nnd"
        "A,pndAucA,tnDG,xndDD,go,aoeD,codDcDDDD,noedcDgcDjDdcAG,todA,vodAtcA,zoAH,dpdAdAC,qp,ipdC,kpcC,mpcAA,"
        "sp,rpdAdAdAcAkBfdcAI,eqdA,gqdAucA,kqDG,oqdDD,xq,rqeD,tqdDcDDDD,eredcDgcDjDdcAG,krdA,mrdAtcA,qrAH,urd"
        "AdAC,hs,zrdC,bscC,dscAA,js,isdAdAdAcAkBfdcAI,vsdA,xsdAucA,btDG,ftdDD,ot,iteD,ktdDcDDDD,vtedcDgcDjDdc"
        "AG,budA,dudAtcA,huAH,ludAdAC,yu,qudC,sucC,uucAA,av,zudAdAdAcAkBfdcAI,mvdA,ovdAucA,svDG,wvdDD,fw,zveD"
        ",bwdDcDDDD,mwedcDgcDjDdcAG,swdA,uwdAtcA,ywAH,cxdAdAC,px,hxdC,jxcC,lxcAA,rx,qxdAdAdAcAkBfdcAI,dydA,fy"
        "dAucA,jyDG,nydDD,wy,qyeD,sydDcDDDD,dzedcDgcDjDdcAG,jzdA,lzdAtcA,pzAH,tzdAdAC,g,ab,yzdC,a,abcC,c,abcA"
        "A,i,ab,h,abdAdAdAcAkBfdcAI,u,abdA,w,abdAucA,a,bbDG,e,bbdDD,n,bb,h,bbeD,j,bbdDcDDDD,u,bbedcDgcDjDdcAG"
        ",a,cbdA,c,cbdAtcA,g,cbAH,k,cbdAdAC,x,cb,p,cbdC,r,cbcC,t,cbcAA,z,cb,y,cbdAdAdAcAkBfdcAI,l,dbdA,n,dbdA"
        "ucA,r,dbDG,v,dbdDD,e,eb,y,dbeD,a,ebdDcDDDD,l,ebedcDgcDjDdcAG,r,ebdA,t,ebdAtcA,x,ebAH,b,fbdAdAC,o,fb,"
        "g,fbdC,i,fbcC,k,fbcAA,q,fb,p,fbdAdAdAcAkBfdcAI,c,gbdA,e,gbdAucA,h,gbcJFdF,jrcFFcJJcdbIIcbHHcbGGcbGGc"
        "bIIcbHHcbGGcbGGcbIIcbHHcbGGcbGGcbIIcbHHcbGGcbGGcbIIcbHHcbGGcbGGcbIIcbHHcbGGcbGGcbIIcbHHcbGGcbGGcbIIc"
        "bHHcbGGcbGGcbIIcbHHcbGGcbGGcbIIcbHHcbGGcbGGcbIIcbHHcbGGcbGGcbIIcbHHcbGGcbGGcb,av,nu,iu,ut,pt,ct,xs,j"
        "s,es,rr,mr,yq,tq,gq,bq,np,ip,vo,qo,co,xn,kn,fn,rm,mm,zl,ul,gl,bl,ok,jk,vj,qj,dj,yi,ki,fi,sh,nh,zg,ug"
        ",hg,cg,of,jf,we,re,de,zd,xd,jv"},
    ::fixy::TextView{
        "ABBcBcBBgCCCCcCcCcCcCCABBcBcBBgCCCCcCcCcCcCCABBcBcBBgCCCCcCcCcCcCCABBcBcBBgCCCCcCcCcCcCCABBcBcBBgCCC"
        "CcCcCcCcCCABBcBcBBgCCCCcCcCcCcCCABBcBcBBgCCCCcCcCcCcCCABBcBcBBgCCCCcCcCcCcCCABBcBcBBgCCCCcCcCcCcCCAB"
        "BcBcBBgCCCCcCcCcCcCCABBcBcBBgCCCCcCcCcCcCCABBcBcBBgCCCCcCcCcCcCCDDDDdcEcCFiCCrleCndCcCCCCyedcCgcCjCd"
        "cFcGB,fbB,hbcB,jbcbAHcCF,rbCC,ac,ubeC,wbdCcCCCC,hcedcCgcCjCdcFcGB,ocB,qccB,sccbAHcCF,adCC,jd,ddeC,fd"
        "dCcCCCC,qdedcCgcCjCdcFcGB,xdB,zdcB,becbAHcCF,jeCC,se,meeC,oedCcCCCC,zeedcCgcCjCdcFcGB,gfB,ifcB,kfcbA"
        "HcCF,sfCC,bg,vfeC,xfdCcCCCC,igedcCgcCjCdcFcGB,pgB,rgcB,tgcbAHcCF,bhCC,kh,eheC,ghdCcCCCC,rhedcCgcCjCd"
        "cFcGB,yhB,aicB,cicbAHcCF,kiCC,ti,nieC,pidCcCCCC,ajedcCgcCjCdcFcGB,hjB,jjcB,ljcbAHcCF,tjCC,ck,wjeC,yj"
        "dCcCCCC,jkedcCgcCjCdcFcGB,qkB,skcB,ukcbAHcCF,clCC,ll,fleC,hldCcCCCC,sledcCgcCjCdcFcGB,zlB,bmcB,dmcbA"
        "HcCF,lmCC,um,omeC,qmdCcCCCC,bnedcCgcCjCdcFcGB,inB,kncB,mncbAHcCF,unCC,do,xneC,zndCcCCCC,koedcCgcCjCd"
        "cFcGB,roB,tocB,vocbAHcCF,dpCC,mp,gpeC,ipdCcCCCC,tpedcCgcCjCdcFcGB,aqB,cqcB,eqcbAHcIEE,kjcEEcIIcdbHHc"
        "bGGcbFFcbFFcbHHcbGGcbFFcbFFcbHHcbGGcbFFcbFFcbHHcbGGcbFFcbFFcbHHcbGGcbFFcbFFcbHHcbGGcbFFcbFFcbHHcbGGc"
        "bFFcbFFcbHHcbGGcbFFcbFFcbHHcbGGcbFFcbFFcbHHcbGGcbFFcbFFcbHHcbGGcbFFcbFFcbHHcbGGcbFFcbFFcb,en,sm,rm,m"
        "m,km,yl,xl,sl,ql,el,dl,yk,wk,kk,jk,ek,ck,qj,pj,kj,ij,wi,vi,qi,oi,ci,bi,wh,uh,ih,hh,ch,ah,og,ng,ig,gg"
        ",uf,tf,of,mf,af,ze,ue,se,ge,fe,ae,zd,xd,kn"},
    ::fixy::TextView{
        "AAAAcAfecAAAAAAABedcBcAAidcAcmlkAAAedcCCcAAAgedcAAAAAAABedcBcAAidcAcmlkAAAedcCCcAAAvgedcAAAAAAABedcB"
        "cAAidcAcmlkAAAedcCCcAAAvgedcAAAAAAABedcBcAAidcAcmlkAAAedcCCcAAAvgedcAAAAAAABedcBcAAidcAcmlkAAAedcCCc"
        "AAAvgedcAAAAAAABedcBcAAidcAcmlkAAAedcCCcAAAvgedcAAAAAAABedcBcAAidcAcmlkAAAedcCCcAAAvgedcAAAAAAABedcB"
        "cAAidcAcmlkAAAedcCCcAAAvgedcAAAAAAABedcBcAAidcAcmlkAAAedcCCcAAAvgedcAAAAAAABedcBcAAidcAcmlkAAAedcCCc"
        "AAAvgedcAAAAAAABedcBcAAidcAcmlkAAAedcCCcAAAvgedcAAAAAAABedcBcAAidcAcmlkAAAedcCCcAAAvgedc,hjb"},
    ::fixy::TextView{
        "AAAAcAfecAAAAAAAdcbAAgcAckjiAAAedcBBcAAAgedcAAAAAAAdcbAAgcAckjiAAAedcBBcAAAtgedcAAAAAAAdcbAAgcAckjiA"
        "AAedcBBcAAAtgedcAAAAAAAdcbAAgcAckjiAAAedcBBcAAAtgedcAAAAAAAdcbAAgcAckjiAAAedcBBcAAAtgedcAAAAAAAdcbAA"
        "gcAckjiAAAedcBBcAAAtgedcAAAAAAAdcbAAgcAckjiAAAedcBBcAAAtgedcAAAAAAAdcbAAgcAckjiAAAedcBBcAAAtgedcAAAA"
        "AAAdcbAAgcAckjiAAAedcBBcAAAtgedcAAAAAAAdcbAAgcAckjiAAAedcBBcAAAtgedcAAAAAAAdcbAAgcAckjiAAAedcBBcAAAt"
        "gedcAAAAAAAdcbAAgcAckjiAAAedcBBcAAAtgedc,jib"}};

// The bytes of the blocks.
inline constexpr ::fixy::FixedArray<std::uint32_t, 223> kProgramSizes{
    19267584u,  102760448u, 25690112u,  51380224u,  12845056u,  6422528u,   3211264u,   8192000u,   4194304u,
    9437184u,   8388608u,   2359296u,   25165824u,  134217728u, 33554432u,  67108864u,  16777216u,  8388608u,
    4194304u,   8192000u,   4194304u,   9437184u,   8388608u,   2359296u,   14155776u,  75497472u,  18874368u,
    37748736u,  9437184u,   4718592u,   2359296u,   8192000u,   4194304u,   9437184u,   8388608u,   2359296u,
    9830400u,   52428800u,  13107200u,  26214400u,  6553600u,   3276800u,   8192000u,   4194304u,   9437184u,
    8388608u,   2359296u,   6291456u,   18874368u,  25165824u,  411705344u, 154389504u, 9437184u,   2359296u,
    7077888u,   3145728u,   6291456u,   18874368u,  25165824u,  25165824u,  411705344u, 154389504u, 9437184u,
    2359296u,   7077888u,   3145728u,   7249920u,   21749760u,  33417600u,  28999680u,  474426080u, 154389504u,
    9437184u,   2359296u,   7077888u,   3145728u,   3096576u,   9289728u,   6096384u,   12386304u,  202636224u,
    154389504u, 9437184u,   2359296u,   7077888u,   3145728u,   10100736u,  30302208u,  64865664u,  40402944u,
    660980064u, 154389504u, 9437184u,   2359296u,   7077888u,   3145728u,   7471104u,   22413312u,  35487744u,
    29884416u,  488900096u, 154389504u, 9437184u,   2359296u,   7077888u,   3145728u,   3883008u,   11649024u,
    9586176u,   15532032u,  254099392u, 154389504u, 9437184u,   2359296u,   7077888u,   3145728u,   5898240u,
    2457600u,   7864320u,   128657920u, 154389504u, 9437184u,   2359296u,   7077888u,   3145728u,   8036352u,
    24109056u,  41060736u,  32145408u,  525889248u, 154389504u, 9437184u,   2359296u,   7077888u,   3145728u,
    5603328u,   2217984u,   7471104u,   122225024u, 154389504u, 9437184u,   2359296u,   7077888u,   3145728u,
    9805824u,   29417472u,  61133184u,  39223296u,  641681376u, 154389504u, 9437184u,   2359296u,   7077888u,
    3145728u,   10641408u,  31924224u,  71995776u,  42565632u,  696360992u, 154389504u, 9437184u,   2359296u,
    7077888u,   3145728u,   24084480u,  92198400u,  96337920u,  35291136u,  197961216u, 141164544u, 15728640u,
    39321600u,  62914560u,  30965760u,  152409600u, 123863040u, 24772608u,  97542144u,  99090432u,  45318144u,
    326432256u, 181272576u, 5799936u,   5346816u,   23199744u,  28409856u,  128288256u, 113639424u, 3047424u,
    12189696u,  42270720u,  284006400u, 169082880u, 39714816u,  250699776u, 158859264u, 25755648u,  105437184u,
    103022592u, 18579456u,  54867456u,  74317824u,  26935296u,  115316736u, 107741184u, 40697856u,  263264256u,
    162791424u, 27623424u,  121284096u, 110493696u, 22904832u,  83387904u,  91619328u,  19857408u,  62674944u,
    79429632u,  18186240u,  52569600u,  72744960u,  5603328u,   4990464u,   22413312u};

inline constexpr ::fixy::FixedArray<ProgramTurn, 51> kProgramTurns{
    ProgramTurn{0, 0, 313},   ProgramTurn{1, 0, 297},   ProgramTurn{1, 0, 297},   ProgramTurn{1, 0, 297},
    ProgramTurn{1, 0, 297},   ProgramTurn{1, 0, 297},   ProgramTurn{1, 12, 297},  ProgramTurn{1, 0, 297},
    ProgramTurn{1, 12, 297},  ProgramTurn{1, 24, 297},  ProgramTurn{1, 0, 297},   ProgramTurn{1, 0, 297},
    ProgramTurn{2, 36, 272},  ProgramTurn{1, 24, 297},  ProgramTurn{2, 36, 272},  ProgramTurn{2, 36, 272},
    ProgramTurn{3, 47, 1044}, ProgramTurn{4, 56, 944},  ProgramTurn{4, 56, 944},  ProgramTurn{4, 56, 944},
    ProgramTurn{4, 56, 944},  ProgramTurn{4, 66, 944},  ProgramTurn{4, 76, 944},  ProgramTurn{4, 86, 944},
    ProgramTurn{4, 96, 944},  ProgramTurn{4, 106, 944}, ProgramTurn{5, 116, 528}, ProgramTurn{4, 125, 944},
    ProgramTurn{5, 135, 528}, ProgramTurn{4, 144, 944}, ProgramTurn{4, 154, 944}, ProgramTurn{6, 164, 245},
    ProgramTurn{6, 167, 245}, ProgramTurn{6, 170, 245}, ProgramTurn{6, 173, 245}, ProgramTurn{6, 176, 245},
    ProgramTurn{6, 179, 245}, ProgramTurn{6, 182, 245}, ProgramTurn{6, 185, 245}, ProgramTurn{7, 188, 221},
    ProgramTurn{6, 190, 245}, ProgramTurn{6, 193, 245}, ProgramTurn{6, 196, 245}, ProgramTurn{6, 199, 245},
    ProgramTurn{6, 202, 245}, ProgramTurn{6, 205, 245}, ProgramTurn{6, 208, 245}, ProgramTurn{6, 211, 245},
    ProgramTurn{6, 214, 245}, ProgramTurn{6, 217, 245}, ProgramTurn{6, 220, 245}};

// The iterations of the program of a pattern.
[[nodiscard]] constexpr ::fixy::View<ProgramTurn const> turns_of(Pattern pattern) noexcept {
    auto const window = [](std::size_t first, std::size_t count) noexcept {
        return ::fixy::View<ProgramTurn const>{kProgramTurns.view()}
            .window(first, count)
            .expect("the table holds each turn");
    };
    if (pattern == Pattern::program_resnet_same_size) return window(0, 6);
    if (pattern == Pattern::program_resnet_new_sizes) return window(6, 10);
    if (pattern == Pattern::program_gpt2_same_length) return window(16, 5);
    if (pattern == Pattern::program_gpt2_new_lengths) return window(21, 10);
    if (pattern == Pattern::program_bert_new_lengths) return window(31, 20);
    ::fixy::unreachable();
}

}  // namespace alloc_cells
