void main(uint id:SV_VertexID,out float4 pos:SV_Position,out float4 uv:UV_SEMANTIC){uv=.5;pos= float4(id==1?3:-1,id==2?3:-1,0,1);}
